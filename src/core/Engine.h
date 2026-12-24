#pragma once
#include <atomic>
#include <memory>
#include <functional>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/LogArchive.h"
#include "core/Event.h"
#include "core/Parser.h"
#include "core/Store.h"
#include "core/Tailer.h"
#include "core/Tracker.h"

namespace eqb {

struct FeedItem {
    uint64_t seq = 0;
    int64_t ts = 0;
    Kind kind = Kind::Unknown;
    std::string text;
    // What the line is about: Loot, the item you ended up with (what a combine created, else what
    // you looted); Kill, who died; Zone, where you went; your own casts, fizzles, interruptions,
    // resisted spells and fades: the spell. Empty otherwise.
    // SpellEmote: the spell, when only one says that message (else empty). Damage: your own, the
    // skill or spell ("Harm Touch X"; empty for anyone else's).
    std::string subject;
    // System "cooldown": the ability's seconds (subject: the ability); System "memorized": 0 (subject:
    // the spell). SpellEmote: 1 if it landed on you. Damage: 1 for a spell's or ability's (not melee).
    // CastBegin/CastInterrupt by someone else: 3 (subject: the spell; target: the caster). Status
    // "awakened" (a mez broken): 4 (subject: the mob; target: who woke it). BuffFade: target is the
    // mob your spell wore off ("Your X spell has worn off of Y."), else empty; value 5 when it
    // didn't wear off but was overwritten ("Your X spell on Y has been overwritten.").
    // System "LOADING, PLEASE WAIT...": -1 (zoning; buff timers don't run until you're in). System
    // "blocked" (your spell didn't take hold): -2 (subject: your spell; target: what blocked it). Chat: 2
    // for a pet you sent away (subject: the pet). Login: seconds since the line before it (how
    // long you were logged out; buff timers don't run then).
    int64_t value = 0;
    std::string target;  // SpellEmote on someone else: who ("a Knight of Innoruuk"); your Damage: whom
};

// What a pet says when you send it away (/pet leave): "Jeker says, 'As you wish, oh great one.'"
inline constexpr std::string_view kPetLeaves = "As you wish, oh great one.";

// A parsed line as the feed carries it (everything but `seq`).
void fillFeedItem(const Event& ev, FeedItem& f);

struct EngineStatus {
    std::string path, character, server;
    int64_t logId = 0;
    uint64_t offset = 0;         // from the log's first line ever, archived ones included; so is `size`
    uint64_t size = 0;
    std::shared_ptr<const LogArchives> archives;  // never null once a log is open
    uint64_t lostParts = 0;      // archived parts that couldn't be read while importing: skipped
    uint64_t lines = 0;          // lines parsed since this log was opened (this run)
    uint64_t unknown = 0;        // ...of which the parser didn't recognise
    bool catchingUp = false;     // still importing history
    bool missing = false;        // log file not found
    double importMBps = 0;
    uint64_t commits = 0;        // bumps whenever new rows hit the database
    uint64_t exports = 0;        // bumps when the game says an /outputfile is written ("Outputfile Complete")
    std::string error;
};

struct Snapshot {
    uint64_t version = 0;
    EngineStatus status;
    SessionStats session;
    EncounterPtr active;               // in-progress encounter (copy), may be null
    std::vector<EncounterPtr> recent;  // finished encounters, newest first
    std::unordered_map<std::string, std::string> pets;  // pet -> owner
};

// Owns the worker thread: tail -> parse -> fold -> SQLite. The UI never touches the parser or
// tracker directly; it polls snapshot() on a timer, which is a short lock and a few pointer copies.
class Engine {
public:
    struct Options {
        std::string dbPath;
        int encounterTimeout = 15;
        bool autoFollow = true;  // switch to whichever character log was written to most recently
        std::shared_ptr<const Parser::SpellMessages> spellMessages;  // from the item knowledge, if there is any
        // The archived parts that come before this log file, going by the zips themselves; nothing if
        // none of them fits it.
        std::function<std::optional<std::vector<ArchivePart>>(const std::string& log)> findArchives;
        std::function<bool(const ArchivePart&, std::string&)> unpack;  // reads an archived part of a log back
    };

    explicit Engine(Options opt);
    ~Engine();

    bool start(std::string* err = nullptr);
    void stop();

    void openLog(const std::string& path);
    void reimport();  // wipe this log's rows and parse it again from byte 0
    // Shortens the log being read: `parts` (already written and checked, following on from what's
    // archived) leave the file. Waits for it; empty when it worked, else why not, with nothing changed.
    std::string archiveLog(const std::vector<ArchivePart>& parts);
    void setEncounterTimeout(int seconds);
    void setAutoFollow(bool on) { autoFollow_ = on; }
    void setPet(const std::string& pet, const std::string& owner);

    Snapshot snapshot() const;
    uint64_t version() const { return version_.load(); }
    // Feed lines with seq > afterSeq (at most `max`, newest kept). Returns the newest seq.
    uint64_t feedSince(uint64_t afterSeq, std::vector<FeedItem>& out, size_t max = 2000) const;
    // What spells say landing and fading (for parsing the log again: the alerts' replay).
    std::shared_ptr<const Parser::SpellMessages> spellMessages() const { return opt_.spellMessages; }
    std::vector<std::pair<std::string, uint32_t>> unknownTop(size_t n) const;
    // The last /consider of a mob (level, description), if you've considered it this run.
    std::optional<Tracker::Con> considerOf(const std::string& mob) const;
    // The mob you considered last, and that consider.
    std::optional<std::pair<std::string, Tracker::Con>> lastConsider() const;

private:
    void run();
    void switchLog(const std::string& path, bool reset);
    void onLine(std::string_view line, uint64_t endOffset);
    std::string shorten(const std::vector<ArchivePart>& parts);
    // The log from its first line ever: what's archived, then the file. All positions are in that.
    void loadPart();  // the archived part to read next, unpacked (not under m_: it takes a moment)
    Tailer::PollResult pollLog(uint64_t budget);
    uint64_t base() const { return archives_->base(); }
    uint64_t position() const { return archivePos_ < base() ? archivePos_ : base() + tailer_.position(); }
    uint64_t checkpoint() const { return archivePos_ < base() ? archivePos_ : base() + tailer_.checkpoint(); }
    void commitPending(bool force = false);
    void maybeAutoFollow();

    Options opt_;
    std::atomic<bool> autoFollow_{true};
    std::atomic<bool> stop_{false};
    std::atomic<uint64_t> version_{1};
    std::thread thread_;

    // The UI's way into m_: it flags itself as waiting, and the worker (which parses in short
    // slices under m_) holds off taking the lock again until the UI has had its turn. A plain
    // mutex isn't fair - the worker would win the re-lock nearly every time.
    std::unique_lock<std::mutex> uiLock() const {
        uiWaiting_.fetch_add(1, std::memory_order_acq_rel);
        std::unique_lock lk(m_);
        uiWaiting_.fetch_sub(1, std::memory_order_acq_rel);
        return lk;
    }
    mutable std::atomic<int> uiWaiting_{0};

    mutable std::mutex m_;  // guards everything below that the UI reads
    std::condition_variable cv_;
    std::optional<std::string> requestOpen_;
    bool requestReset_ = false;
    std::optional<std::vector<ArchivePart>> requestArchive_;
    std::optional<std::string> archiveAnswer_;
    std::optional<int> requestTimeout_;
    std::vector<std::pair<std::string, std::string>> requestPets_;

    Store store_;  // worker thread only
    Parser parser_;
    Tracker tracker_;
    Tailer tailer_;
    std::shared_ptr<const LogArchives> archives_ = std::make_shared<LogArchives>();
    uint64_t archivePos_ = 0;   // while below base(): reading what's archived
    std::string partText_;      // the part being read
    uint64_t partStart_ = 0, partEnd_ = 0;
    Event ev_;
    EngineStatus status_;
    uint64_t recoveryEnd_ = 0;  // replay an interrupted fight up to the last committed offset
    std::optional<Tracker> recovery_;  // keep partially replayed totals out of UI snapshots
    // Batches the database wouldn't take (disk full, an I/O error), oldest first: tried again
    // before anything newer, so a later commit never moves the offset past one that wasn't saved.
    struct Unsaved {
        Pending batch;
        uint64_t offset;
        int64_t logId;
        std::string headSig;
        std::optional<uint64_t> fightStart;
    };
    std::deque<Unsaved> unsaved_;
    // What the database already has. With nothing new to store it's left alone; a place in the log
    // that merely moved on (chat, or blows in a fight still open) is saved every few seconds - a
    // crash before then only means reading those lines again.
    struct Saved {
        int64_t logId = 0;
        uint64_t offset = 0;
        std::string headSig;
        std::optional<uint64_t> fightStart;
        std::chrono::steady_clock::time_point at;
    } saved_;
    int64_t lastFollowCheck_ = 0;
    uint64_t lineStart_ = 0;  // file offset where the next line begins
    int64_t lastLineTs_ = 0;  // the previous line's time (a login says how long since)

    std::vector<FeedItem> ring_;
    uint64_t feedSeq_ = 0;
    std::unordered_map<std::string, uint32_t> unknown_;
};

}  // namespace eqb
