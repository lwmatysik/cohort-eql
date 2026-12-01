#pragma once
// Exaltations (EverQuest Legends): an item's focus, click, worn or proc effect taken off it - once
// the item is levelled up - and slotted into another item. The receiving item needs a level for
// each kind of slot: +1 focus, +2 click, +3 worn, +4 proc (eqlwiki "Exaltations", CC BY-SA 4.0).
#include <string>
#include <string_view>

namespace eqb::exalt {

// The item level a slot of this kind opens at; 0 for a kind that isn't an exaltation.
int slotLevel(std::string_view kind);
// "Focus", "Click", "Worn", "Proc"; empty for others.
const char* kindName(std::string_view kind);

// An effect without its rank, and the rank: "Burning Affliction III" -> {"burning affliction", 3}.
// No numeral: rank 1.
struct Family {
    std::string base;  // lower-case
    int rank = 1;
};
Family family(std::string_view effect);

}  // namespace eqb::exalt
