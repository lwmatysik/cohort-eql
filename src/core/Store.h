#pragma once
#include "core/Quests.h"
#include "core/LogArchive.h"
#include "core/LevelStats.h"
#include <cstdint>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/Tracker.h"

struct sqlite3;
struct sqlite3_stmt;

namespace eqb {

// SQLite persistence. One Store per thread: the engine's worker writes through its own, and the
// UI opens a second, read-mostly connection (WAL mode lets both run at once).
//
// What is stored is the *result* of parsing - encounters with per-actor/per-skill totals, kills,
// loot, coin, XP, levels - plus the byte offset each log has been parsed up to. Raw combat lines
// are never stored; that's what keeps the database small and the app's memory flat.
class Store {
public:
    Store() = default;
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;

    bool open(const std::string& path, std::string* err = nullptr);
    // Every commit on this connection reaches the disk before it returns (synchronous=FULL), not
    // just the next checkpoint: for what you enter by hand (the hunt list), which a power cut
    // shouldn't take back. The log's import doesn't need it: what's lost is read again.
    void setDurable();

    // Before the database is opened. A damaged one (a power cut or crash mid-write, a failing
    // disk) is moved aside and the newest good backup put in its place - or a new one started,
    // and the logs read again; what you entered by hand (hunt list, crawl rares) is copied over
    // from the damaged one if it still reads. A healthy one is backed up, at most once a day (two
    // kept: <path>.backup-1, the newer, and -2).
    struct Health {
        enum class State { Ok, Restored, Fresh } state = State::Ok;
        std::string damaged;     // where the damaged one went
        std::string backup;      // the backup put in its place (Restored)
        bool salvaged = false;   // your hunt list etc. copied over from the damaged one
        bool backedUp = false;   // a backup made just now
    };
    static Health protect(const std::string& path, int64_t now);
    const std::string& path() const { return path_; }  // as given to open()
    void close();
    bool isOpen() const { return db_ != nullptr; }

    struct LogRow {
        int64_t id = 0;
        std::string path, character, server, headSig;
        uint64_t offset = 0;
        std::optional<uint64_t> fightStart;  // replay this range up to offset after an interrupted fight
    };
    // Finds or creates the row for this log file.
    LogRow logFor(const std::string& path, const std::string& character, const std::string& server);
    // Wipe everything parsed from one log so it can be re-imported from byte 0.
    void resetLog(int64_t logId);

    // The parts of this log that were moved into zips, oldest first. Positions (offsets, a fight's
    // log_start and log_end) count from the first line ever, so moving lines changes none of them.
    std::vector<ArchivePart> archives(int64_t logId);
    // Moving lines out changes a file and this database, which can't happen in one step. The parts
    // are noted first, with how the shortened log will start; then the file is changed; then they
    // count. Settling (when a log is opened) finishes or forgets one that was interrupted.
    bool planArchive(int64_t logId, const std::vector<ArchivePart>& parts, const std::string& newSignature);
    bool finishArchive(int64_t logId);
    void settleArchive(int64_t logId, const std::string& path);
    // What the zips themselves say, when this database doesn't know (it was lost, or is an older
    // copy). `signature`: the log's start now, if the file begins elsewhere than was thought.
    bool adoptArchives(int64_t logId, const std::vector<ArchivePart>& parts, const std::optional<std::string>& signature);

    // Persist one batch of records and the new checkpoint atomically.
    bool commit(int64_t logId, uint64_t offset, const std::string& headSig, const Pending& p,
                std::optional<uint64_t> fightStart = std::nullopt);

    // --- loading on resume ---
    std::vector<EncounterPtr> recentEncounters(int64_t logId, int limit);
    EncounterPtr encounter(int64_t id);  // one fight in full, by its row id

    // A fight as the fight browser lists it, without the details.
    struct FightRow {
        int64_t id = 0, start = 0, end = 0;
        std::string title, zone;
        int64_t totalDealt = 0, youDealt = 0;
        int64_t duration() const { return end > start ? end - start + 1 : 1; }
    };
    // Fights that started before `before`, newest first, optionally filtered by mob or zone text and
    // by start time (`from` inclusive, `to` exclusive; 0 = unbounded).
    std::vector<FightRow> fights(int64_t logId, const std::string& filter, int64_t before, int limit, int64_t from = 0,
                                 int64_t to = 0);
    int64_t countFights(int64_t logId, const std::string& filter, int64_t from = 0, int64_t to = 0);
    // Local calendar days ("2026-11-21") that have at least one fight.
    std::vector<std::string> fightDays(int64_t logId);
    SessionStats loadSession(int64_t logId);
    std::vector<std::pair<std::string, std::string>> pets(int64_t logId);

    // --- queries for the UI ---
    struct LootRow { int64_t ts; std::string item, source, zone, disposition; int64_t qty; };
    std::vector<LootRow> loot(int64_t logId, const std::string& filter, int limit);
    // Your Auction House sales, newest first: `copper` is what reached you after commission; `to`
    // the character it went to, if another of yours listed it.
    struct SaleRow { int64_t ts; std::string item; int64_t qty, copper; std::string to; };
    std::vector<SaleRow> sales(int64_t logId, const std::string& filter, int limit);
    // What you've looted in a zone and its instances ("Nektropos Castle 2 (Adaptive)"), per item and
    // the mob it came from: how many, how many of those you sold on the spot, when last.
    struct ZoneLootRow {
        std::string item, mob;
        int64_t qty = 0, sold = 0, last = 0;
        int64_t drops = 0;  // the kills it came from (qty counts several at a time)
    };
    std::vector<ZoneLootRow> lootIn(int64_t logId, const std::string& zone);
    // What a mob has dropped for you, anywhere: per item, how many kills it came from (`drops`),
    // how many in all, how many you sold on the spot, and when last. Most often first.
    struct MobDropRow {
        std::string item;
        int64_t drops = 0, qty = 0, sold = 0, last = 0;
    };
    std::vector<MobDropRow> dropsFrom(int64_t logId, const std::string& mob);
    int64_t killsOf(int64_t logId, const std::string& mob);  // seen killed, by anyone
    // Kills seen in a zone and its instances, by mob (anyone's: you loot your group's too).
    std::unordered_map<std::string, int64_t> killsIn(int64_t logId, const std::string& zone);
    // Kills seen by zone (as the log names it, instance and all) and mob: how many, and the last.
    struct ZoneKillRow { std::string zone, mob; int64_t kills = 0, last = 0; };
    std::vector<ZoneKillRow> killsByZone(int64_t logId);
    // Coin since `since`, by where it came from (corpse, sold, item, vendor, split, other).
    std::vector<std::pair<std::string, int64_t>> coinBySource(int64_t logId, int64_t since);
    // How many of each item whose name is LIKE `like` you've looted (not sold) since `since`.
    std::vector<std::pair<std::string, int64_t>> lootCounts(int64_t logId, int64_t since, const std::string& like);

    struct MobRow { std::string mob; int64_t kills = 0, byYou = 0, last = 0; std::string zone; };
    std::vector<MobRow> killsByMob(int64_t logId, const std::string& filter, int limit);

    struct DayRow { std::string day; double xpPct = 0; int64_t xpTicks = 0, kills = 0, copper = 0, loot = 0, encounters = 0; };
    std::vector<DayRow> daily(int64_t logId, int limit);

    struct LogListRow { int64_t id; std::string path, character, server; uint64_t offset; };
    std::vector<LogListRow> logs();

    // --- overview dashboard ---
    // Login times, newest first. Each one starts a play session.
    std::vector<int64_t> logins(int64_t logId, int limit);

    struct Summary {
        int64_t start = 0, end = 0;  // end = last recorded activity in the range
        int kills = 0, deaths = 0, aa = 0;
        int64_t drops = 0, copper = 0;
        double xpPct = 0;
        std::vector<std::string> zones;  // in order of first visit
    };
    Summary summarize(int64_t logId, int64_t from, int64_t to);

    struct KillRow { int64_t ts; std::string mob, zone; double xpPct = -1; };  // xpPct < 0: no XP line
    std::vector<KillRow> recentKills(int64_t logId, int limit);

    struct Leveling {
        int level = 0;
        int64_t levelTs = 0;
        double pctIntoLevel = -1;   // XP since the last ding, or < 0 when the log can't say
        double xpLastHour = 0;      // percent of a level
        int aaLastHour = 0;
        int killsLastHour = 0;
        int64_t copperLastHour = 0;  // coin looted, sold for, and split
        int64_t activeSecsLastHour = 0;
        std::vector<double> xpBuckets;  // XP per 10 minutes over the hour, oldest first
    };
    // Everything is relative to `anchor` (the time of the latest log activity).
    Leveling leveling(int64_t logId, int64_t anchor);
    // Everything the Leveling tab works from (core/LevelStats).
    LevelInput levelInput(int64_t logId);

    // (level reached, seconds of play it took), newest first. Offline gaps (> 10 minutes without
    // any recorded activity) are not counted as play.
    std::vector<std::pair<int, int64_t>> levelTimes(int64_t logId, int count);

    struct MobInfo {
        int64_t yourKills = 0, seenKilled = 0, lastKilled = 0;
        std::vector<std::pair<std::string, int64_t>> drops;  // item, times looted from this mob
    };
    MobInfo mobInfo(int64_t logId, const std::string& mob);

    struct DeathRow {
        int64_t ts = 0;
        std::string zone, killer;
        int64_t recentDamage = 0;
        std::vector<Pending::Named> bySource, bySkill;
    };
    std::optional<DeathRow> lastDeath(int64_t logId);
    std::vector<DeathRow> deaths(int64_t logId, int limit);  // newest first

    // What you've looted (not sold), per item: the best upgrade tier you've had, counting combines
    // ("...to create a Fine Steel Scimitar +4"). `key` is Knowledge::keyOf's base name.
    struct GearRow { std::string key, name; int tier = 0; int64_t last = 0, looted = 0; };
    std::vector<GearRow> gear(int64_t logId);

    // Faction changes the log reported. The game prints adjustments, not standings, so these are
    // sums of what you've seen, not where you stand. `bound`: +1 the last word was "could not
    // possibly get any better", -1 "...worse". `since*`: changes from `since` on (a session).
    struct FactionRow {
        std::string faction;
        int64_t net = 0, ups = 0, downs = 0, last = 0, sinceNet = 0, sinceHits = 0;
        int bound = 0;
    };
    std::vector<FactionRow> factions(int64_t logId, int64_t since);
    struct FactionHit { int64_t ts; std::string zone; int64_t delta; int bound; };
    std::vector<FactionHit> factionHistory(int64_t logId, const std::string& faction, int limit);

    // Your spells that hit something in fights since `since`, with hit counts (most first).
    std::vector<std::pair<std::string, int64_t>> yourSpells(int64_t logId, int64_t since);

    // Tasks the log saw, newest first: when last assigned and updated (0 = never), how many
    // updates; achievements are rows too (achievement = true, `last` when earned).
    struct TaskRow { std::string task; int64_t assigned = 0, updated = 0; int updates = 0; bool achievement = false; int64_t last = 0; };
    std::vector<TaskRow> tasks(int64_t logId);
    // What the log saw you do that a quest's step might ask for, each once: when first and last.
    std::vector<Deed> questDeeds(int64_t logId);

    // What the "/outputfile ..." files and /who go out of date after: your last own /who line (and
    // the level it said), your last level up, and the last achievement the log saw you earn.
    struct ExportMarks {
        int64_t whoTs = 0, levelTs = 0;
        int whoLevel = 0, level = 0;
    };
    ExportMarks exportMarks(int64_t logId);
    // The achievements the log says you completed after `since`, oldest first, each once.
    std::vector<std::string> achievementsSince(int64_t logId, int64_t since);
    // Your last own /who line: when, and the level, classes ("SHD/SHM/NEC") and race it said.
    struct WhoRow {
        int64_t ts = 0;
        int level = 0;
        std::string classes, race;
    };
    std::optional<WhoRow> lastWho(int64_t logId);
    // Items you've looted and kept (not sold) since `since`, each once, newest first.
    std::vector<std::string> keptSince(int64_t logId, int64_t since, int limit);

    // Your treasure hunt: items you want, per character (kept across re-imports).
    struct HuntRow { std::string item, slot, trio, note; int64_t added = 0; };
    std::vector<HuntRow> hunt(const std::string& character);
    void addHunt(const std::string& character, const HuntRow& r);  // replaces an existing entry
    void removeHunt(const std::string& character, const std::string& item);

    // Your history with one item, as the loot lines name it.
    struct ItemHistory {
        int64_t looted = 0, lines = 0, first = 0, last = 0, sold = 0;
        int64_t auctioned = 0, auctionCopper = 0;  // sold on the Auction House: how many, for how much
        std::vector<std::pair<std::string, int64_t>> byMob;   // most first
        struct Zone {
            std::string zone;
            int64_t drops = 0;
            int64_t fightSeconds = 0;  // time spent fighting in that zone: the rate's denominator
        };
        std::vector<Zone> byZone;
        std::vector<std::pair<std::string, int64_t>> byDay;   // "2026-11-21", oldest first
    };
    ItemHistory itemHistory(int64_t logId, const std::string& item);

    // Every /loc you typed, oldest first (zone is the zone name as the log printed it).
    struct LocRow { int64_t ts; std::string zone; double x, y, z; };
    std::vector<LocRow> locs(int64_t logId);

    // AAs you trained, by ability: highest rank reached and the points spent getting there.
    struct AARow { std::string ability; int rank; int64_t spent; int64_t last; int purchases; };
    std::vector<AARow> aaTrained(int64_t logId);

    // Your kills per mob (mobKey form), for labelling named mobs on maps.
    std::unordered_map<std::string, int64_t> killCounts(int64_t logId);

    // What Dungeon Crawl tracking needs, newer than `since`: zone entries, every kill seen (yours
    // and others'), and completed crawls. All in time order.
    struct CrawlEvents {
        std::vector<std::pair<int64_t, std::string>> zoneIns;  // ts, zone
        struct Kill { int64_t ts; std::string zone, mob, killer; };
        std::vector<Kill> kills;
        std::vector<std::pair<int64_t, std::string>> completions;  // ts, zone
        std::vector<std::pair<int64_t, std::string>> instances;    // ts, zone (no instance number)
    };
    CrawlEvents crawlEvents(int64_t logId, int64_t since);
    // Moves whenever a loot row is added or removed (the newest row's id): instant, so what you own
    // is worked out again only when there's new loot, not on every save.
    int64_t lootMark();

    // Every kill in a raid instance ("... - Solo 4 (Refined)"), and every task line, in time order.
    struct RaidEvents {
        struct Kill { int64_t ts; std::string zone, mob; };
        struct Task { int64_t ts; std::string task, event; };
        std::vector<Kill> kills;
        std::vector<Task> tasks;
    };
    RaidEvents raidEvents(int64_t logId);
    // The motes and fragments of potential you've looted (not sold): ts, zone, item, how many.
    std::vector<std::tuple<int64_t, std::string, std::string, int64_t>> moteLoot(int64_t logId);
    // Your own Dungeon Crawl rare-list corrections (kept across re-imports): zone key -> (name, include).
    std::vector<std::tuple<std::string, std::string, bool>> crawlOverrides();
    void setCrawlOverride(const std::string& zoneKey, const std::string& nameKey, const std::string& name, bool include);
    void clearCrawlOverride(const std::string& zoneKey, const std::string& nameKey);

    // Each zone name the log entered: how often, when last, and your kills there.
    struct ZoneVisit { std::string zone; int64_t visits, last, kills; };
    std::vector<ZoneVisit> zoneVisits(int64_t logId);

    // True if open() found an older data layout and cleared it for a rebuild from the logs.
    bool rebuilt() const { return rebuilt_; }

    std::string lastError() const;

private:
    bool exec(const char* sql);
    sqlite3_stmt* prep(const char* sql);
    void insertEncounter(int64_t logId, const Encounter& e);
    std::shared_ptr<Encounter> readEncounterRow(void* stmt);  // a cached statement positioned on a row
    void loadDetails(int64_t id, const std::shared_ptr<Encounter>& e);

    sqlite3* db_ = nullptr;
    std::string path_;
    bool rebuilt_ = false;
    std::string failed_;  // why the last commit failed
    std::vector<std::pair<const char*, sqlite3_stmt*>> cache_;
};

}  // namespace eqb
