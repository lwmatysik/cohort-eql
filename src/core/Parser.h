#pragma once
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "core/Text.h"

#include "core/Event.h"
#include "core/Timestamp.h"

namespace eqb {

// Classifies one EverQuest log line into an Event.
//
// No regular expressions: each family is recognised by cheap anchors (prefix, suffix, a
// distinctive infix) and then split with find/rfind. The order of checks matters - the most
// common line shapes are tried first, and a family whose anchor is a subset of another's is
// tried after it.
class Parser {
public:
    explicit Parser(std::string character = {});

    // Names equal to the logging character are folded to "You", like "you"/"YOU"/"yourself".
    void setCharacter(std::string character) { character_ = std::move(character); }
    const std::string& character() const { return character_; }

    // `line` is one log line without its newline. Returns false if it carries no timestamp.
    bool parse(std::string_view line, Event& ev);

    // Classify just the message part (no timestamp). Exposed for tests.
    void classify(std::string_view text, Event& ev) const;

    // What spells say when they land, from the item knowledge: on you ("You feel your life force
    // drain away.") and on someone else, keyed by what follows the name (" staggers.",
    // "'s blood simmers."). The value is the spell, or "" when several spells share the message.
    // `fades`: what you see when one wears off you ("The darkness fades.").
    struct SpellMessages {
        StrMap<std::string> you, other, fades;
        // Pets: landing lines (keys of `other`) only pet-only spells say ("'s eyes gleam with
        // madness." - Augment Death and its kin), and those spells' names, lower case, no rank.
        StrMap<char> petOther, petSpells;
        // The landing lines pet-only spells and charms say, whoever else says them (" goes berserk."):
        // which of those spells do, as "|burnout|...|". And the spells that summon a pet, and those
        // that charm a mob, like petSpells.
        StrMap<std::string> petLines;
        StrMap<char> summonSpells, charmSpells;
        // Build from the wiki's (message on you, message on others, fade message, spell name), and
        // the names of the spells cast only on a pet of those that summon one, and of the charms.
        static std::shared_ptr<const SpellMessages> build(
            const std::vector<std::tuple<std::string, std::string, std::string, std::string>>& spells,
            const std::vector<std::string>& petSpells = {}, const std::vector<std::string>& summonSpells = {},
            const std::vector<std::string>& charmSpells = {});
    };
    void setSpellMessages(std::shared_ptr<const SpellMessages> m) { spellMsgs_ = std::move(m); }

private:
    std::string_view norm(std::string_view name) const;

    bool damage(std::string_view t, Event& ev) const;
    bool dot(std::string_view t, Event& ev) const;
    bool miss(std::string_view t, Event& ev) const;
    bool heal(std::string_view t, Event& ev) const;
    bool casts(std::string_view t, Event& ev) const;
    bool isCharm(std::string_view spell) const;
    bool resist(std::string_view t, Event& ev) const;
    bool youLines(std::string_view t, Event& ev) const;
    bool other(std::string_view t, Event& ev) const;
    bool chat(std::string_view t, Event& ev) const;
    bool system(std::string_view t, Event& ev) const;
    bool status(std::string_view t, Event& ev) const;
    bool emote(std::string_view t, Event& ev) const;

    std::string character_;
    TimestampParser stamps_;
    std::shared_ptr<const SpellMessages> spellMsgs_;
};

// Parses "1 platinum, 7 silver and 2 copper" into copper. Returns false if nothing matched.
bool parseCoin(std::string_view s, int64_t& copper);

}  // namespace eqb
