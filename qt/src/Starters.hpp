#pragma once
#include "corrupt/recipe.h"

#include <QString>
#include <vector>

// The example recipes that come with the app (the corruption_examples resources), the
// gentlest first. Shared by the panel's recipe list and the remote page (#53).
struct Starter
{
    QString resource;
    corrupt::Recipe recipe;
};
const std::vector<Starter> &bundled_starters();
// Whether it shows something soon in any game, untouched: every rule fires by itself, on
// the graphics, colours or sprites or on the picture and sound chips. Not the ROM or work RAM: the game
// may not come to a changed byte there for minutes. What Surprise Me picks from.
bool shows_by_itself(const corrupt::Recipe &recipe);
