#pragma once
#include <cstdint>
#include <string_view>

namespace eqb {

enum class Kind : uint8_t {
    Unknown,
    Damage,        // actor -> target, amount, skill, dtype, crit
    Miss,          // actor -> target, skill (verb), extra = miss|parry|dodge|riposte|block|absorb
    Heal,          // actor healed target, amount (amount2 = raw/overheal-inclusive), skill = spell
    CastBegin,     // actor, skill = spell; flag = yours, of a spell only for your pet
    CastFizzle,    // actor = You, skill
    CastInterrupt, // actor, skill
    BuffFade,      // actor = owner (You / pet), skill, target = who it faded from (optional)
    Resist,        // actor = caster, target, skill, flag = incoming (you resisted)
    Kill,          // actor = killer (may be empty), target = victim
    Death,         // actor = killer (may be empty), target = You
    Zone,          // target = zone name
    Exp,           // pct, flag = party/raid, extra = "bonus" when it came with a bonus
    Level,         // amount = new level
    AAGain,        // amount = gained, amount2 = total unspent
    AASpend,       // skill = ability, amount = rank, amount2 = cost
    Loot,          // skill = item, amount = qty, target = source mob (may be empty), extra = disposition,
                   // amount2 = copper it sold for ("sold"), mods = what it became ("combined"); "merged":
                   // two you had became skill, amount 0
    Coin,          // amount = copper value, extra = source (corpse|item|vendor|split|other); the
                   // coin table also has "sold" rows, from Loot
    PetOwner,      // actor = pet, target = owner
    GroupJoin,     // actor
    GroupLeave,    // actor
    Chat,          // actor = speaker, extra = channel, skill = message
    Login,         // "Welcome to EverQuest ..."
    LogOn,         // "Logging to 'eqlog.txt' is now *ON*."
    Consider,      // actor = mob, amount = level, extra = description
    SkillUp,       // skill, amount = new value
    ItemProc,      // skill = item
    Faction,       // target = faction, amount = delta
    Stance,        // skill = stance ("defensive")
    Invocation,    // skill = invocation ("recovery")
    InstanceMade,  // "Player X creating instance The Ruins of Old Guk 5300.": target = zone, actor = player
    CrawlDone,     // "You have completed the Dungeon Crawl and earned reward loot!"
    Location,      // /loc: x, y, z (map axes: the game prints "Y, X, Z")
    System,        // the game talking about itself: "You can't use that command right now...", "Insufficient Mana..."; extra = a short code
                   // ("blocked": your skill didn't take hold, target = the spell on you that blocked it)
    Status,        // something done to you: stunned, rooted, diseased, summoned...; extra = what, flag = it started (false: it ended)
    Task,          // a task (quest) assigned or updated, an achievement or a collection: skill = its name,
                   // extra = assigned|updated|achievement|collection-page|collection-chapter|collection-book
    Sale,          // an Auction House listing sold: skill = item, amount = qty, amount2 = copper after commission,
                   // target = the character the coin went to if not you (a sale listed by another of yours)
    SpellEmote,    // a spell's landing message ("A gnoll staggers."): target = who (You or a name), skill = the spell if only one says that;
                   // flag = only pet-only spells say it ("'s eyes gleam with madness.")
    Target,        // "Targeted (NPC): Emperor Ganak": target = its name
    Offer,         // an item put in the trade window: skill = item, amount = how many, target = who for
    Trade,         // how that went: extra = done | cancelled | incomplete ("must turn in all quest items at once")
    Count_
};

const char* kindName(Kind k);

enum class DmgType : uint8_t { None, Melee, Spell, DoT, DS };
const char* dmgTypeName(DmgType t);

// One parsed line. All string_views point into the original line buffer (or static literals),
// so an Event is only valid while that line is alive. Consumers copy what they keep.
struct Event {
    Kind kind = Kind::Unknown;
    DmgType dtype = DmgType::None;
    bool crit = false;
    bool flag = false;
    int64_t ts = 0;       // Unix epoch seconds (local wall clock resolved by the host zone)
    int64_t amount = 0;
    int64_t amount2 = -1;
    double pct = 0.0;
    double x = 0, y = 0, z = 0;  // Location only
    std::string_view text;    // message with the "[timestamp] " prefix removed
    std::string_view actor;
    std::string_view target;
    std::string_view skill;
    std::string_view extra;   // CastBegin, yours: "summon" for a spell that summons a pet, "charm" for a
                              // charm (BuffFade: flag). SpellEmote: the pet-only spells and charms that
                              // say the line, "|burnout|..." (Parser::SpellMessages)
    std::string_view mods;    // trailing "(Critical Riposte)" contents, if any; Loot: what a combine created

    void clear() { *this = Event{}; }
};

}  // namespace eqb
