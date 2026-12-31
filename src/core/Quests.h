#pragma once
// Quests as the wiki's quest pages describe them, read for the Quests tab: the header lines most
// pages start with, which classes a quest is for, and which of its items are rewards. No Qt.
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace eqb {

// "Start Zone: Oggok", "Quest Giver: Lork", "Minimum Level: 26", "Classes: All", "Related Zones: ...",
// "Related NPCs: ...": the lines before the walkthrough. Missing ones are empty.
struct QuestHeader {
    std::string startZone, giver, minLevel, classes, relatedZones, relatedNpcs;
    int level = 0;  // the first number in minLevel, 0 if none
};
QuestHeader parseQuestHeader(std::string_view text);

// Whether a quest's "Classes:" line takes any of these classes (full names: "Shadow Knight").
// "All", "Any" or nothing: everyone. "Erudite Necromancer" is a Necromancer's.
bool questForClasses(std::string_view classesLine, const std::vector<std::string>& names);

// Which of a quest's items (the wiki's items that name it) are its rewards: one its page lists as a
// reward, or that stands alone on a line, as an armor page heads each piece. The rest are what you
// collect and hand in.
bool questReward(std::string_view item, std::string_view pageText, const std::vector<std::string>& listedRewards);

// A quest page's text, line by line, as the Quests tab lays it out. The header lines the tab shows
// on its own (start zone, giver, level, classes) and wiki leftovers ("__NOTOC__") are dropped.
struct QuestLine {
    enum class Kind {
        Heading,  // "The Dusty Tome:" (without the colon)
        Step,     // "- Give the letter to Duriek" (without the dash)
        Numbered, // "2. harmony. Just harmony the NPCs" (without the number)
        Note,     // "NOTE: ...", "(IMPORTANT NOTE: ...", "Note: ..." (a "Note:" prefix dropped)
        YouSay,   // "You say, 'Hail, Capt Linarius": what you say
        NpcSays,  // "Capt Linarius says 'Hail, traveler!": who, and what
        Fact,     // "Related Zones: Various" before the walkthrough: key, and value
        Text,
    };
    Kind kind = Kind::Text;
    std::string text;
    std::string who;        // NpcSays: the speaker; Fact: the key
    bool optional = false;  // Step: "(Optional) ..." (dropped from text) or "[OPTIONAL ..."
    bool important = false; // Note: shouted ("MAKE 100% CERTAIN", "IMPORTANT", "DO NOT")
};
std::vector<QuestLine> questLines(std::string_view text);

// Something you did, as the log showed it.
struct Deed {
    enum class Kind {
        Hail,  // npc
        Say,   // npc, what: the words
        Give,  // npc, what: the item (it kept it)
        Loot,  // what: the item
        Kill,  // npc: the mob, "a rock golem"
        Have,  // what: an item you have now, by your inventory file (no time)
    };
    Kind kind = Kind::Hail;
    std::string npc, what;
    int64_t first = 0, last = 0, times = 1;
};

// Does this line of a walkthrough tell you to do something ("Hail Kurron Ni", "Give the Dusty Tome to
// Duriek")? Rather than a price, a faction hit or a remark.
bool questAction(std::string_view line);

// What you did that this step asks for; empty if the log doesn't show all of it. `items`: the quest's
// items, to know them in the text. A step it can't check for certain (a sum of money, a place to go)
// is never done by itself.
std::vector<Deed> questStepDone(std::string_view step, const std::vector<std::string>& items, const std::vector<Deed>& deeds);

// Zones and how they join (the wiki's walking connections and translocators), by zone id: how many
// zones away everything is, and the way there.
class ZoneGraph {
public:
    struct Hop {
        int64_t from = 0, to = 0;
        std::string kind, note;  // "walk" / "translocator" ("Translocator Jempar")
    };
    // A walking connection goes both ways; a translocator only the way it's listed.
    void add(int64_t from, int64_t to, const std::string& kind, const std::string& note);
    std::map<int64_t, int> hops(int64_t from) const;  // zone -> zones away (from itself: 0)
    std::vector<Hop> route(int64_t from, int64_t to) const;  // fewest hops; empty if none (or the same zone)
    bool empty() const { return out_.empty(); }

private:
    std::map<int64_t, std::vector<Hop>> out_;
};

}  // namespace eqb
