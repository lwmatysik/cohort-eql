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
