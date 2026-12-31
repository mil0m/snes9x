#include "RecipeActions.hpp"
#include "RuleEditor.hpp"
#include "corrupt/library.h"
#include "corrupt/rule_text.h"

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QWidget>

using namespace corrupt;

bool shows_by_itself(const Recipe &recipe)
{
    return !recipe.rules.empty() && std::all_of(recipe.rules.begin(), recipe.rules.end(), [](const Rule &r) {
        // On what is drawn or heard, not what the game keeps: measured on two games, noise in work RAM
        // or sound memory often did nothing for ten seconds, and all of these did within five.
        auto t = r.range.target;
        bool seen = t == Target::VRAM || t == Target::CGRAM || t == Target::OAM || t == Target::PICTURE || t == Target::SOUND;
        return r.enabled && r.when.type == TriggerType::EveryFrames && seen;
    });
}

namespace
{
QString qs(const std::string &s)
{
    return QString::fromStdString(s);
}
} // namespace

RecipeActions::RecipeActions(CorruptionControl &control, QWidget *parent, std::vector<Starter> starters)
    : control(control), parent(parent), starter_list(std::move(starters))
{
    pick = [](size_t count) { return size_t(QRandomGenerator::global()->bounded(quint32(count))); };
    confirm = [this](const QString &title, const QString &question) {
        return QMessageBox::question(dialogParent(), title, question) == QMessageBox::Yes;
    };
    askUnsaved = [this](const QString &title, const QString &name) {
        QMessageBox box(QMessageBox::Warning, title,
                        QObject::tr("Save the changes to \"%1\" first?").arg(name),
                        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, dialogParent());
        box.setInformativeText(QObject::tr("If you don't save them, they're gone."));
        box.setDefaultButton(QMessageBox::Save);
        box.setEscapeButton(QMessageBox::Cancel);
        switch (box.exec())
        {
        case QMessageBox::Save: return Unsaved::Save;
        case QMessageBox::Discard: return Unsaved::Discard;
        default: return Unsaved::Cancel;
        }
    };
    askText = [this](const QString &title, const QString &label, const QString &text) -> std::optional<QString> {
        bool ok = false;
        auto value = QInputDialog::getText(dialogParent(), title, label, QLineEdit::Normal, text, &ok);
        if (!ok)
            return std::nullopt;
        return value;
    };
    askFile = [this](bool save, const QString &title, const QString &start, const QString &filter) {
        return save ? QFileDialog::getSaveFileName(dialogParent(), title, start, filter)
                    : QFileDialog::getOpenFileName(dialogParent(), title, start, filter);
    };
    editor = [this](const Rule &rule, const QString &title) -> std::optional<Rule> {
        auto status = this->control.status();
        SizedMemory sizes;
        sizes.sizes = status.sizes;
        RuleEditor dialog(rule, this->control.regions(), sizes, dialogParent());
        dialog.setAreas(this->control.areas()); // a rule on an area stays on it
        dialog.setTriggers(this->control.triggers(), status.script_triggers);
        dialog.setAllRules(status.intensity);
        std::vector<std::pair<uint32_t, QString>> engines;
        for (auto &[site, name] : status.script_choices)
            engines.push_back({ site, QString::fromStdString(name) });
        dialog.setScriptEngines(engines);
        std::vector<std::pair<uint32_t, QString>> states;
        for (auto &[site, name] : status.state_choices)
            states.push_back({ site, QString::fromStdString(name) });
        dialog.setStateJumps(states);
        dialog.setWords(status.words);
        dialog.setRamKinds(this->control.ramKinds());
        dialog.setRamShowing(this->control.ramShowing());
        dialog.setTryer(tryer);
        dialog.setWindowTitle(title);
        if (dialog.exec() != QDialog::Accepted)
            return std::nullopt;
        return dialog.rule();
    };
}

QWidget *RecipeActions::dialogParent() const
{
    auto active = QApplication::activeWindow();
    return active ? active : parent;
}

void RecipeActions::listsChanged()
{
    refreshEntries();
    if (changed)
        changed();
}

void RecipeActions::tell(const QString &text, bool error)
{
    if (say)
        say(text, error);
}

const std::vector<RecipeEntry> &RecipeActions::refreshEntries()
{
    entry_list = control.status().game_loaded ? control.recipes() : std::vector<RecipeEntry>{};
    return entry_list;
}

bool RecipeActions::confirmDiscard(const QString &action)
{
    auto status = control.status();
    // An Untitled recipe with anything in it (#74) is worth asking about, rules or not.
    bool worth_keeping = status.has_recipe && status.edited && !status.blank &&
                         (!status.recipe_path.empty() || status.untitled || !status.rules.empty());
    if (!worth_keeping)
        return true;
    switch (askUnsaved(action, qs(status.engine.recipe_name)))
    {
    case Unsaved::Save: return save(); // a new recipe asks for its name; cancelling that cancels this
    case Unsaved::Discard: return true;
    case Unsaved::Cancel: return false;
    }
    return false;
}

bool RecipeActions::choose(const QString &choice)
{
    auto status = control.status();
    if (!status.game_loaded)
    {
        tell(QObject::tr("Load a game first"), true);
        return false;
    }
    bool mine = choice.startsWith("mine:");
    bool starter = choice.startsWith("starter:");
    size_t index = size_t(choice.section(':', 1).toInt());
    if ((!mine && !starter) || (mine && index >= entry_list.size()) || (starter && index >= starter_list.size()))
        return false;
    // Its own copy: saving first reads the list again, and the same place in it is another recipe.
    std::optional<RecipeEntry> picked;
    if (mine)
        picked = entry_list[index];
    if (!confirmDiscard(QObject::tr("Load recipe")))
        return false;

    std::vector<std::string> problems;
    QString loaded;
    bool other_version = false;
    if (mine)
    {
        auto &entry = *picked;
        if (!entry.recipe)
        {
            tell(QObject::tr("Can't load %1:\n%2")
                     .arg(qs(entry.path.filename().string()), qs(entry.errors.empty() ? "" : entry.errors[0])),
                 true);
            return false;
        }
        problems = control.loadRecipe(*entry.recipe, entry.path);
        loaded = qs(entry.name);
        other_version = entry.sha_mismatch;
    }
    else
    {
        problems = loadStarter(index);
        loaded = qs(starter_list[index].recipe.name);
    }
    if (!problems.empty())
    {
        QStringList lines;
        for (auto &p : problems)
            lines << qs(p);
        tell(QObject::tr("This recipe doesn't fit this game:\n") + lines.join("\n"), true);
        return false;
    }
    tell(other_version ? QObject::tr("Loaded %1. It was made for another version of this ROM, so addresses may differ.")
                             .arg(loaded)
         : starter     ? QObject::tr("Loaded the starter %1. Press Corrupt to try it; Save keeps your own copy.").arg(loaded)
                       : QObject::tr("Loaded %1. Press Corrupt to start.").arg(loaded));
    return true;
}

std::vector<std::string> RecipeActions::loadStarter(size_t index)
{
    auto status = control.status();
    Recipe recipe = starter_list[index].recipe;
    recipe.game = status.game;
    // A starter's ROM range means "the whole game", up to its size: fit it to this one.
    for (auto &rule : recipe.rules)
        if (rule.range.target == Target::ROM && !rule.rect && status.rom_size && rule.range.last >= status.rom_size)
            rule.range.last = uint32_t(status.rom_size - 1);
    return control.loadRecipe(recipe, {});
}

bool RecipeActions::surprise()
{
    if (!control.status().game_loaded)
    {
        tell(QObject::tr("Load a game first"), true);
        return false;
    }
    if (!confirmDiscard(QObject::tr("Surprise Me")))
        return false;
    std::vector<size_t> left;
    for (size_t i = 0; i < starter_list.size(); i++)
        if (i != surprised && shows_by_itself(starter_list[i].recipe))
            left.push_back(i);
    if (left.empty() && surprised < starter_list.size())
        left.push_back(surprised); // the only one there is
    while (!left.empty())
    {
        size_t at = pick(left.size()) % left.size();
        size_t index = left[at];
        left.erase(left.begin() + std::ptrdiff_t(at));
        if (!loadStarter(index).empty())
            continue; // not for this game: another
        surprised = index;
        control.setActive(true);
        tell(QObject::tr("Surprise: %1. Back to Normal undoes it; Surprise Me, in the menu beside Save, picks another.")
                 .arg(qs(starter_list[index].recipe.name)));
        return true;
    }
    tell(QObject::tr("No starter fits this game."), true);
    return false;
}

void RecipeActions::newRecipe()
{
    if (!control.status().game_loaded)
        return tell(QObject::tr("Load a game first"), true);
    if (!confirmDiscard(QObject::tr("New recipe")))
        return;
    control.newRecipe({}); // Untitled: the name comes at Save (#74)
    tell(QObject::tr("New Untitled recipe. Add a rule, turn a function off or paint, and Save to give it a name."));
}

bool RecipeActions::save()
{
    auto status = control.status();
    if (!status.has_recipe)
    {
        tell(QObject::tr("Load a recipe first"), true);
        return false;
    }
    if (status.recipe_path.empty())
        return saveAs(); // a new recipe or a starter: it needs a name first
    auto result = control.save();
    if (!result.error.empty())
    {
        tell(QObject::tr("Couldn't save: %1").arg(qs(result.error)), true);
        return false;
    }
    listsChanged();
    tell(QObject::tr("Saved %1").arg(qs(result.path.filename().string())));
    return true;
}

bool RecipeActions::saveAs()
{
    auto status = control.status();
    if (!status.has_recipe)
    {
        tell(QObject::tr("Load a recipe first"), true);
        return false;
    }
    // Whose file a name would write over: another recipe's, not the one this came from. Names
    // that differ only in signs and capitals share a file.
    auto recipes = control.recipes();
    auto taken_by = [&](const QString &name) -> const RecipeEntry * {
        auto file = qs(recipe_file_stem(name.trimmed().toStdString()));
        for (auto &e : recipes)
            if (e.path != status.recipe_path && qs(e.path.stem().string()).compare(file, Qt::CaseInsensitive) == 0)
                return &e;
        return nullptr;
    };
    QString offer = qs(status.engine.recipe_name);
    if (status.untitled)
    {
        QString base = offer = QObject::tr("My recipe");
        for (int n = 2; taken_by(offer); n++)
            offer = base + " " + QString::number(n);
    }
    auto name = askText(QObject::tr("Save recipe"), QObject::tr("Name:"), offer);
    if (!name || name->trimmed().isEmpty())
        return false;
    if (auto *other = taken_by(*name);
        other && !confirm(QObject::tr("Replace recipe"),
                          QObject::tr("There is already a recipe \"%1\" (%2). Replace it with this one?")
                              .arg(qs(other->name), qs(other->path.filename().string()))))
        return false;
    auto result = control.saveAs(name->trimmed().toStdString(), status.notes);
    if (!result.error.empty())
    {
        tell(QObject::tr("Couldn't save: %1").arg(qs(result.error)), true);
        return false;
    }
    listsChanged();
    tell(QObject::tr("Saved %1").arg(qs(result.path.filename().string())));
    return true;
}

void RecipeActions::share()
{
    auto status = control.status();
    if (!status.has_recipe)
        return tell(QObject::tr("Load a recipe first"), true);
    QString name = qs(status.engine.recipe_name).trimmed().replace(QRegularExpression("[^A-Za-z0-9 _-]"), "_");
    auto path = askFile(true, QObject::tr("Share recipe"), QDir::home().filePath(name + ".s9xrecipe"),
                        QObject::tr("Shared recipe (*.s9xrecipe)"));
    if (path.isEmpty())
        return;
    auto err = control.shareRecipe(path.toStdString());
    if (!err.empty())
        return tell(qs(err), true);
    tell(QObject::tr("Saved %1. Send it to a friend: they choose Import in the Workshop's Recipe page.")
             .arg(QDir::toNativeSeparators(path)));
}

void RecipeActions::import()
{
    if (!control.status().game_loaded)
        return tell(QObject::tr("Load a game first"), true);
    if (!confirmDiscard(QObject::tr("Import recipe")))
        return;
    auto path = askFile(false, QObject::tr("Import a shared recipe"), QDir::homePath(),
                        QObject::tr("Shared recipe (*.s9xrecipe)"));
    if (path.isEmpty())
        return;
    std::string name;
    TriggerImport triggers;
    auto err = control.importRecipe(path.toStdString(), name, triggers);
    listsChanged();
    if (!err.empty())
        return tell(QObject::tr("Couldn't import: %1").arg(qs(err)), true);
    // The triggers it brought are the game's now (UX-26): say which, and which got another name.
    QString also;
    if (!triggers.added.empty())
    {
        QStringList names;
        for (auto &added : triggers.added)
            names << qs(added);
        also += " " + (names.size() == 1 ? QObject::tr("It brought the trigger %1.") : QObject::tr("It brought the triggers %1."))
                          .arg(names.join(", "));
    }
    for (auto &[was, now] : triggers.renamed)
        also += " " + QObject::tr("Your own %1 means something else, so its %1 is %2 here.").arg(qs(was), qs(now));
    tell(QObject::tr("Imported %1 into this game's recipes.%2 Press Corrupt to try it.").arg(qs(name), also));
}

void RecipeActions::addRule()
{
    if (!control.status().has_recipe)
        return tell(QObject::tr("Load a recipe or start a new one first"), true);
    addRule(default_rule(), QObject::tr("Add Rule"));
}

bool RecipeActions::addRule(const Rule &from, const QString &title)
{
    auto rule = editor(from, title);
    if (!rule)
        return false;
    if (auto err = control.addRule(*rule); !err.empty())
    {
        tell(QObject::tr("Couldn't add the rule: %1").arg(qs(err)), true);
        return false;
    }
    return true;
}

// Whether that row is another rule by now: a friend on the remote page can load a recipe or
// change its rules while a dialog is open here.
bool RecipeActions::rulesMoved(const PanelStatus &then)
{
    auto now = control.status();
    if (now.recipe_generation == then.recipe_generation && now.rules_generation == then.rules_generation &&
        now.rules.size() == then.rules.size())
        return false;
    tell(QObject::tr("The recipe's rules changed while that was open, so nothing was changed. Try again."), true);
    return true;
}

void RecipeActions::editRule(int row)
{
    auto status = control.status();
    if (row < 0 || row >= int(status.rules.size()))
        return;
    auto rule = editor(status.rules[size_t(row)], QObject::tr("Edit Rule"));
    if (!rule)
        return;
    if (rulesMoved(status))
        return;
    rule->salt = control.status().rules[size_t(row)].salt; // the crash guard may have re-rolled it meanwhile
    if (auto err = control.replaceRule(size_t(row), *rule); !err.empty())
        tell(QObject::tr("Couldn't change the rule: %1").arg(qs(err)), true);
}

void RecipeActions::duplicateRule(int row)
{
    auto status = control.status();
    if (row < 0 || row >= int(status.rules.size()))
        return;
    Rule copy = status.rules[size_t(row)];
    copy.name += " copy";
    if (auto err = control.addRule(copy); !err.empty())
        tell(QObject::tr("Couldn't duplicate the rule: %1").arg(qs(err)), true);
}

void RecipeActions::removeRule(int row)
{
    auto status = control.status();
    if (row < 0 || row >= int(status.rules.size()))
        return;
    auto name = qs(status.rules[size_t(row)].name);
    if (!confirm(QObject::tr("Remove rule"), QObject::tr("Remove the rule \"%1\"?").arg(name)))
        return;
    if (rulesMoved(status))
        return;
    if (auto err = control.removeRule(size_t(row)); !err.empty())
        tell(QObject::tr("Couldn't remove the rule: %1").arg(qs(err)), true);
}
