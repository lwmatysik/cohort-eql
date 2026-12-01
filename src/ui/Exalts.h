#pragma once
// How an item's exaltations read across the app: a short line for table columns, a section for
// item cards, and whether any is worth having (new to you, or better than yours).
#include <QColor>
#include <QString>

#include <string_view>

namespace eqb::ui {

class Gear;

// "Focus: Spell Haste III ★" - each effect the item can give up, marked new (★) or better (▲)
// when `gear` knows what you have. Empty if it has none.
QString exaltShort(std::string_view item, const Gear* gear);
// For an item card: each effect, the slot level it needs, and how it stands against yours.
QString exaltHtml(std::string_view item, const Gear* gear, bool full);
// Worth a look: one of its effects is new to you or better than yours.
bool exaltWanted(std::string_view item, const Gear* gear);
QColor exaltColour();  // the colour those are marked in

}  // namespace eqb::ui
