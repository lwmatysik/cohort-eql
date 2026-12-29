#include "core/Engine.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>

#include "core/LogDiscovery.h"
#include "core/Paths.h"

namespace eqb {

namespace {
constexpr size_t kRingSize = 4000;
constexpr size_t kUnknownCap = 20000;
constexpr std::chrono::seconds kPlaceEvery{5};  // how often a place in the log that only moved on is saved
constexpr uint64_t kBatchBytes = 4u << 20;     // bytes parsed per database commit
constexpr uint64_t kSliceBytes = 128u << 10;   // bytes parsed per lock hold (~0.6 ms), so the UI never waits long
constexpr uint64_t kCatchUpSlack = 256u << 10; // "live" once within this of EOF

std::string shapeOf(std::string_view text) {
    std::string s;
    s.reserve(text.size());
    bool inDigits = false;
    for (char c : text) {
        if (c >= '0' && c <= '9') {
            if (!inDigits) s.push_back('#');
            inDigits = true;
        } else {
            s.push_back(c);
            inDigits = false;
        }
    }
    return s;
}
}  // namespace

Engine::Engine(Options opt) : opt_(std::move(opt)), autoFollow_(opt_.autoFollow) {
    parser_.setSpellMessages(opt_.spellMessages);
    ring_.resize(kRingSize);
    Tracker::Config cfg;
    cfg.encounterTimeout = opt_.encounterTimeout;
    tracker_.setConfig(cfg);
}

Engine::~Engine() { stop(); }

bool Engine::start(std::string* err) {
    if (thread_.joinable()) return true;
    if (!store_.open(opt_.dbPath, err)) return false;
    stop_ = false;
    thread_ = std::thread([this] { run(); });
    return true;
}

void Engine::stop() {
    if (!thread_.joinable()) return;
    {
        const auto lk = uiLock();
        stop_ = true;
    }
    cv_.notify_all();
    thread_.join();
}

void Engine::openLog(const std::string& path) {
    {
        const auto lk = uiLock();
        requestOpen_ = path;
        requestReset_ = false;
    }
    cv_.notify_all();
}

void Engine::reimport() {
    {
        const auto lk = uiLock();
        if (status_.path.empty()) return;
        requestOpen_ = status_.path;
        requestReset_ = true;
    }
    cv_.notify_all();
}

std::string Engine::archiveLog(const std::vector<ArchivePart>& parts) {
    if (!thread_.joinable()) return "no log is open";
    auto lk = uiLock();
    if (requestArchive_ || archiveAnswer_) return "it's already being done";
    requestArchive_ = parts;
    cv_.notify_all();
    cv_.wait(lk, [this] { return archiveAnswer_ || stop_; });
    const std::string answer = archiveAnswer_.value_or("Cohort is closing");
    archiveAnswer_.reset();
    requestArchive_.reset();
    return answer;
}

// On the worker, between polls. Everything read so far is saved first, so the only thing left to go
// wrong is the change itself (see Store::planArchive).
std::string Engine::shorten(const std::vector<ArchivePart>& parts) {
    std::string path;
    {
        std::lock_guard lk(m_);
        path = status_.path;
        if (path.empty() || parts.empty()) return "no log is open";
        uint64_t at = base();
        for (const auto& p : parts) {
            if (p.start != at || p.end <= p.start) return "the log isn't what was archived";
            at = p.end;
        }
        if (recovery_ || checkpoint() < at) return "the log is still being read";
        if (tracker_.active()) return "a fight is going on";
    }
    commitPending(true);
    if (!unsaved_.empty()) return "the database can't be written to";
    const uint64_t oldBase = base(), newBase = parts.back().end, at = checkpoint();
    const int64_t id = status_.logId;
    std::string err;
    if (!Tailer::startsAs(path, tailer_.signature())) return "the log isn't what was archived";
    if (!cutLog(path, newBase - oldBase, [&](const std::string& sig) { return store_.planArchive(id, parts, sig); }, err)) {
        store_.settleArchive(id, path);  // (the file's still the old one: forgotten)
        return err;
    }
    // The file is changed: from here it's a matter of noting it. If the database won't take that now,
    // opening the log again does it.
    store_.finishArchive(id);
    auto a = std::make_shared<LogArchives>(*archives_);
    a->parts.insert(a->parts.end(), parts.begin(), parts.end());
    std::lock_guard lk(m_);
    archives_ = std::move(a);
    archivePos_ = base();
    tailer_.open(path, at - newBase, Tailer::signatureOf(path));
    status_.archives = archives_;
    saved_ = {};
    version_++;
    return {};
}

void Engine::loadPart() {
    while (archivePos_ < base() && !(archivePos_ >= partStart_ && archivePos_ < partEnd_)) {
        const ArchivePart* part = nullptr;
        uint64_t next = base();  // where the parts go on, if one's missing here
        for (const auto& p : archives_->parts) {
            if (archivePos_ >= p.start && archivePos_ < p.end) part = &p;
            if (p.start > archivePos_) next = std::min(next, p.start);
        }
        if (part && archives_->unpack && archives_->unpack(*part, partText_) && partText_.size() == part->end - part->start) {
            partStart_ = part->start;
            partEnd_ = part->end;
            return;
        }
        // Gone or damaged: its lines can't be had, but the rest of the log can.
        std::lock_guard lk(m_);
        archivePos_ = part ? part->end : next;
        lineStart_ = archivePos_;
        ++status_.lostParts;
        version_++;
    }
    if (archivePos_ >= base() && partEnd_) {
        std::string().swap(partText_);
        partStart_ = partEnd_ = 0;
    }
}

Tailer::PollResult Engine::pollLog(uint64_t budget) {
    if (archivePos_ >= base()) {
        const uint64_t least = recoveryEnd_ > base() ? recoveryEnd_ - base() : 0;
        auto r = tailer_.poll(budget, [this](std::string_view line, uint64_t end) { onLine(line, base() + end); }, least);
        r.fileSize += base();
        return r;
    }
    Tailer::PollResult r;
    r.fileSize = status_.size;
    const std::string_view text = partText_;
    size_t at = static_cast<size_t>(archivePos_ - partStart_);
    while (at < text.size() && r.bytesRead < budget) {
        const size_t nl = text.find('\n', at);
        const size_t next = nl == std::string_view::npos ? text.size() : nl + 1;
        std::string_view line = text.substr(at, (nl == std::string_view::npos ? next : nl) - at);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (!line.empty()) {
            onLine(line, partStart_ + next);
            ++r.lines;
        }
        r.bytesRead += next - at;
        at = next;
    }
    archivePos_ = partStart_ + at;
    return r;
}

void Engine::setEncounterTimeout(int seconds) {
    const auto lk = uiLock();
    requestTimeout_ = seconds;
}

void Engine::setPet(const std::string& pet, const std::string& owner) {
    {
        const auto lk = uiLock();
        requestPets_.emplace_back(pet, owner);
    }
    cv_.notify_all();
}

Snapshot Engine::snapshot() const {
    const auto lk = uiLock();
    Snapshot s;
    s.version = version_.load();
    s.status = status_;
    s.session = tracker_.session();
    if (const Encounter* a = tracker_.active(); a && a->yours()) s.active = std::make_shared<Encounter>(*a);
    s.recent.assign(tracker_.recent().begin(), tracker_.recent().end());
    s.pets.insert(tracker_.pets().begin(), tracker_.pets().end());
    if (!tracker_.charmed().empty()) s.pets.emplace(tracker_.charmed(), "You");
    return s;
}

uint64_t Engine::feedSince(uint64_t afterSeq, std::vector<FeedItem>& out, size_t max) const {
    const auto lk = uiLock();
    uint64_t oldest = feedSeq_ > kRingSize ? feedSeq_ - kRingSize + 1 : 1;
    uint64_t from = std::max(afterSeq + 1, oldest);
    if (feedSeq_ >= from && feedSeq_ - from + 1 > max) from = feedSeq_ - max + 1;
    for (uint64_t s = from; s <= feedSeq_; ++s) out.push_back(ring_[s % kRingSize]);
    return feedSeq_;
}

std::optional<Tracker::Con> Engine::considerOf(const std::string& mob) const {
    const auto lk = uiLock();
    if (const Tracker::Con* c = tracker_.considerOf(mob)) return *c;
    return std::nullopt;
}

std::optional<std::pair<std::string, Tracker::Con>> Engine::lastConsider() const {
    const auto lk = uiLock();
    const std::string& mob = tracker_.lastConsidered();
    if (mob.empty()) return std::nullopt;
    if (const Tracker::Con* c = tracker_.considerOf(mob)) return std::pair{mob, *c};
    return std::nullopt;
}

std::vector<std::pair<std::string, uint32_t>> Engine::unknownTop(size_t n) const {
    // Rank by pointer and copy only the top n strings: tens of thousands of shapes, under the lock.
    const auto lk = uiLock();
    std::vector<const std::pair<const std::string, uint32_t>*> ptrs;
    ptrs.reserve(unknown_.size());
    for (const auto& e : unknown_) ptrs.push_back(&e);
    const size_t k = std::min(n, ptrs.size());
    std::partial_sort(ptrs.begin(), ptrs.begin() + static_cast<std::ptrdiff_t>(k), ptrs.end(),
                      [](const auto* a, const auto* b) { return a->second > b->second; });
    std::vector<std::pair<std::string, uint32_t>> v;
    v.reserve(k);
    for (size_t i = 0; i < k; ++i) v.emplace_back(ptrs[i]->first, ptrs[i]->second);
    return v;
}

void fillFeedItem(const Event& ev, FeedItem& f) {
    f.value = ev.kind == Kind::System && ev.extra == "cooldown" ? ev.amount
              : ev.kind == Kind::SpellEmote && ev.target == "You" ? 1
              : ev.kind == Kind::Damage && ev.dtype != DmgType::Melee ? 1
              : ev.kind == Kind::System && ev.extra == "loading" ? -1
              : ev.kind == Kind::System && ev.extra == "blocked" ? -2
              : ev.kind == Kind::Chat && ev.skill == kPetLeaves ? 2
              : (ev.kind == Kind::CastBegin || ev.kind == Kind::CastInterrupt) && ev.actor != "You" ? 3
              : ev.kind == Kind::Status && ev.extra == "awakened" ? 4
              : ev.kind == Kind::BuffFade && ev.extra == "overwritten" ? 5
              : ev.kind == Kind::AASpend ? ev.amount : 0;
    f.ts = ev.ts;
    f.kind = ev.kind;
    f.text.assign(ev.text);
    if ((ev.kind == Kind::SpellEmote && ev.target != "You") || (ev.kind == Kind::Damage && ev.actor == "You") ||
        (ev.kind == Kind::BuffFade && ev.actor == "You"))
        f.target.assign(ev.target);
    else if (f.value == 3 || f.value == 4) f.target.assign(ev.actor);  // someone's cast: who; a mez broken: who woke it
    else if (f.value == -2) f.target.assign(ev.target);                // blocked: by what
    else f.target.clear();
    switch (ev.kind) {
        case Kind::Loot: f.subject.assign(ev.mods.empty() ? ev.skill : ev.mods); break;
        case Kind::Kill:
        case Kind::Zone: f.subject.assign(ev.target); break;
        // Your own spells: what it was (the spell timers follow these).
        case Kind::CastBegin:
        case Kind::CastFizzle:
        case Kind::CastInterrupt:
        case Kind::BuffFade:
        case Kind::Resist:
            // Someone else beginning or losing a cast too (value 3, `target` the caster), for their mezzes.
            if (ev.actor == "You" || f.value == 3) f.subject.assign(ev.skill);
            else f.subject.clear();
            break;
        case Kind::Status:  // a mez broken: on whom (value 4; `target` who woke it)
            if (f.value == 4) f.subject.assign(ev.target);
            else f.subject.clear();
            break;
        case Kind::Damage:  // your damage: with what (an ability's use, for its reuse timer)
            if (ev.actor == "You") f.subject.assign(ev.skill);
            else f.subject.clear();
            break;
        case Kind::Chat:  // a pet you sent away: who (its spells went with it)
            if (ev.skill == kPetLeaves) f.subject.assign(ev.actor);
            else f.subject.clear();
            break;
        case Kind::SpellEmote:  // a spell landing: which (when only one spell says that); `target` says on whom
            f.subject.assign(ev.skill);
            break;
        case Kind::System:  // an ability's cooldown: which, and how long; a spell memorized or scribed: which
            if (ev.extra == "cooldown" || ev.extra == "memorized" || ev.extra == "scribed" || ev.extra == "blocked") f.subject.assign(ev.skill);
            else f.subject.clear();
            break;
        case Kind::AASpend:  // an AA bought: which (value: its rank now)
            f.subject.assign(ev.skill);
            break;
        default: f.subject.clear();
    }
}

void Engine::onLine(std::string_view line, uint64_t endOffset) {
    const uint64_t start = lineStart_;
    lineStart_ = endOffset;
    if (!parser_.parse(line, ev_)) return;
    Tracker& target = recovery_ ? *recovery_ : tracker_;
    target.setPosition(start, endOffset);
    target.apply(ev_);
    if (recovery_) return;  // already seen by the feed and alerts before the interruption
    ++status_.lines;
    if (ev_.kind == Kind::System && ev_.extra == "outputfile" && !status_.catchingUp) ++status_.exports;  // (live only)

    FeedItem& f = ring_[(++feedSeq_) % kRingSize];
    f.seq = feedSeq_;
    fillFeedItem(ev_, f);
    if (ev_.kind == Kind::Login) f.value = lastLineTs_ > 0 && ev_.ts > lastLineTs_ ? ev_.ts - lastLineTs_ : 0;
    lastLineTs_ = ev_.ts;

    if (ev_.kind == Kind::Unknown) {
        ++status_.unknown;
        std::string shape = shapeOf(ev_.text);
        auto it = unknown_.find(shape);
        if (it != unknown_.end()) ++it->second;
        else if (unknown_.size() < kUnknownCap) unknown_.emplace(std::move(shape), 1);
    }
}

void Engine::commitPending(bool force) {
    if (recovery_) return;  // keep the original checkpoint until replay is complete
    Pending batch;
    uint64_t offset;
    int64_t logId;
    std::optional<uint64_t> fightStart;
    {
        std::lock_guard lk(m_);
        std::swap(batch, tracker_.pending());
        offset = checkpoint();
        logId = status_.logId;
        if (const auto* fight = tracker_.active()) fightStart = fight->logStart;
    }
    if (logId == 0) return;
    if (batch.empty() && unsaved_.empty() && saved_.logId == logId && saved_.fightStart == fightStart && saved_.headSig == tailer_.signature()) {
        if (saved_.offset == offset) return;
        if (!force && offset > saved_.offset && std::chrono::steady_clock::now() - saved_.at < kPlaceEvery) return;
    }
    unsaved_.push_back({std::move(batch), offset, logId, tailer_.signature(), fightStart});
    bool saved = false, failedBefore = unsaved_.size() > 1;
    while (!unsaved_.empty()) {
        Unsaved& u = unsaved_.front();
        if (!store_.commit(u.logId, u.offset, u.headSig, u.batch, u.fightStart)) {
            // Kept to try again. A very long outage drops the oldest - the offset saved before it
            // stays put meanwhile, so a restart reads it all from the log again anyway.
            constexpr size_t kMaxUnsaved = 20000;
            if (unsaved_.size() > kMaxUnsaved) unsaved_.pop_front();
            std::lock_guard lk(m_);
            status_.error = "database write failed: " + store_.lastError() + " - will retry";
            version_++;
            return;
        }
        saved = saved || !u.batch.empty();
        saved_ = {u.logId, u.offset, u.headSig, u.fightStart, std::chrono::steady_clock::now()};
        unsaved_.pop_front();
    }
    if (saved || failedBefore) {
        std::lock_guard lk(m_);
        if (failedBefore && status_.error.rfind("database write failed", 0) == 0) status_.error.clear();
        ++status_.commits;
        version_++;
    }
}

void Engine::switchLog(const std::string& path, bool reset) {
    // Finish whatever the previous log had in flight.
    {
        std::lock_guard lk(m_);
        tracker_.flush();
    }
    commitPending(true);
    // What still wouldn't save belongs to the log left behind: its offset never moved past it, so
    // coming back to that log reads it again.
    unsaved_.clear();
    saved_ = {};

    LogInfo info = describeLog(path);
    Store::LogRow row = store_.logFor(path, info.character, info.server);
    store_.settleArchive(row.id, path);  // an archiving a crash interrupted: done, or never happened
    auto archives = std::make_shared<LogArchives>();
    archives->parts = store_.archives(row.id);
    // The zips say where they belong. If the database was lost or put back from an older copy, or the
    // data folder moved, they know better. Positions don't change, so what was read stays read.
    if (opt_.findArchives) {
        if (auto found = opt_.findArchives(path)) {
            LogArchives there;
            there.parts = std::move(*found);
            const bool moved = there.base() != archives->base();
            const bool lost = std::any_of(archives->parts.begin(), archives->parts.end(), [](const ArchivePart& p) {
                std::error_code ec;
                return !std::filesystem::exists(toPath(p.path), ec);
            });
            if ((moved || lost) && store_.adoptArchives(row.id, there.parts, moved ? std::optional(Tailer::signatureOf(path)) : std::nullopt))
                archives->parts = store_.archives(row.id);
        }
    }
    row = store_.logFor(path, info.character, info.server);
    archives->unpack = opt_.unpack;
    if (reset) {
        store_.resetLog(row.id);
        row.offset = 0;
        row.headSig.clear();
    }
    SessionStats session = store_.loadSession(row.id);
    auto recent = store_.recentEncounters(row.id, static_cast<int>(Tracker::Config{}.recentLimit));
    auto pets = store_.pets(row.id);

    std::lock_guard lk(m_);
    Tracker::Config cfg;
    cfg.encounterTimeout = opt_.encounterTimeout;
    tracker_ = Tracker(cfg);
    tracker_.setCharacter(info.character);
    recoveryEnd_ = row.fightStart && *row.fightStart < row.offset ? row.offset : 0;
    recovery_.reset();
    if (recoveryEnd_) {
        recovery_.emplace(cfg).seed(session, recent, pets);
        recovery_->setCharacter(info.character);
    }
    tracker_.seed(std::move(session), std::move(recent), std::move(pets));
    parser_ = Parser(info.character);
    parser_.setSpellMessages(opt_.spellMessages);
    lineStart_ = recoveryEnd_ ? *row.fightStart : row.offset;
    archives_ = std::move(archives);
    archivePos_ = std::min(lineStart_, base());
    partStart_ = partEnd_ = 0;
    tailer_.open(path, lineStart_ > base() ? lineStart_ - base() : 0, row.headSig);
    lastLineTs_ = 0;
    status_ = EngineStatus{};
    status_.path = path;
    status_.character = info.character;
    status_.server = info.server;
    status_.logId = row.id;
    status_.offset = lineStart_;
    status_.size = base() + info.size;
    status_.archives = archives_;
    status_.catchingUp = recoveryEnd_ || status_.size > lineStart_ + kCatchUpSlack;
    unknown_.clear();
    version_++;
}

void Engine::maybeAutoFollow() {
    if (!autoFollow_) return;
    int64_t now = static_cast<int64_t>(std::time(nullptr));
    if (now - lastFollowCheck_ < 5) return;
    lastFollowCheck_ = now;
    std::string current;
    {
        std::lock_guard lk(m_);
        current = status_.path;
    }
    if (current.empty()) return;
    std::string dir = fromPath(toPath(current).parent_path());
    auto logs = discoverLogs({dir});
    if (logs.empty() || logs.front().path == current) return;
    LogInfo cur = describeLog(current);
    // Only switch to a log that is actively being written and is newer than ours.
    if (logs.front().modified > cur.modified && now - logs.front().modified < 60) switchLog(logs.front().path, false);
}

void Engine::run() {
    using clock = std::chrono::steady_clock;
    auto importStart = clock::now();
    uint64_t importBytes = 0;

    while (!stop_) {
        std::optional<std::string> open;
        bool reset = false;
        {
            std::lock_guard lk(m_);
            open.swap(requestOpen_);
            reset = requestReset_;
            requestReset_ = false;
            if (requestTimeout_) {
                opt_.encounterTimeout = *requestTimeout_;
                Tracker::Config cfg;
                cfg.encounterTimeout = *requestTimeout_;
                tracker_.setConfig(cfg);
                if (recovery_) recovery_->setConfig(cfg);
                requestTimeout_.reset();
            }
            for (auto& [pet, owner] : requestPets_) tracker_.setPet(pet, owner, static_cast<int64_t>(std::time(nullptr)));
            if (!requestPets_.empty()) version_++;
            requestPets_.clear();
        }
        if (requestArchive_ && !archiveAnswer_) {  // (only this thread answers it)
            std::string answer = shorten(*requestArchive_);
            std::lock_guard lk(m_);
            archiveAnswer_ = std::move(answer);
            cv_.notify_all();
        }
        if (open) {
            switchLog(*open, reset);
            importStart = clock::now();
            importBytes = 0;
        }

        bool haveLog;
        {
            std::lock_guard lk(m_);
            haveLog = !status_.path.empty();
        }
        if (!haveLog) {
            std::unique_lock lk(m_);
            cv_.wait_for(lk, std::chrono::milliseconds(300), [this] { return stop_ || requestOpen_ || (requestArchive_ && !archiveAnswer_); });
            continue;
        }

        // Parse up to a commit's worth, a slice at a time: the lock (which snapshot() and the
        // feed take) is let go between slices, so a big import never stalls the UI thread.
        uint64_t bytesRead = 0;
        bool idle = false;
        while (!stop_) {
            loadPart();
            while (uiWaiting_.load(std::memory_order_acquire) > 0) std::this_thread::yield();  // the UI goes first
            std::lock_guard lk(m_);
            const uint64_t budget = recovery_ ? std::min(kSliceBytes, recoveryEnd_ - position()) : kSliceBytes;
            const bool archived = archivePos_ < base();
            const auto r = pollLog(budget);
            bytesRead += r.bytesRead;
            if (r.missing != status_.missing) version_++;
            status_.missing = r.missing;
            if (!r.missing) status_.size = r.fileSize;
            status_.offset = checkpoint();
            if (r.truncated) {
                // Finish the old file's fight before taking any lines from its replacement.
                tracker_.flush();
                recovery_.reset();
                recoveryEnd_ = 0;
                lineStart_ = base();
                lastLineTs_ = 0;
                version_++;
                continue;
            }
            if (recovery_ && position() == recoveryEnd_) {
                recovery_->finishRecovery(tracker_.session());
                for (const auto& p : tracker_.pending().pets) recovery_->setPet(p.pet, p.owner, p.ts);
                tracker_ = std::move(*recovery_);
                recovery_.reset();
                recoveryEnd_ = 0;
                version_++;
            }
            bool wasCatchingUp = status_.catchingUp;
            status_.catchingUp = recovery_ || status_.size > status_.offset + kCatchUpSlack;
            if (wasCatchingUp) {
                importBytes += r.bytesRead;
                double secs = std::chrono::duration<double>(clock::now() - importStart).count();
                if (secs > 0) status_.importMBps = (importBytes / 1048576.0) / secs;
            }
            if (r.lines) version_++;
            if (r.bytesRead == 0 && bytesRead == 0) {
                bool had = tracker_.active() != nullptr;
                tracker_.tick(static_cast<int64_t>(std::time(nullptr)));
                if (had && !tracker_.active()) version_++;
            }
            if ((!archived && r.bytesRead < budget) || bytesRead >= kBatchBytes || requestOpen_) {
                idle = !archived && r.bytesRead < budget;
                break;
            }
        }
        commitPending();

        if (idle) {
            maybeAutoFollow();
            std::unique_lock lk(m_);
            cv_.wait_for(lk, std::chrono::milliseconds(250),
                         [this] { return stop_ || requestOpen_ || !requestPets_.empty() || (requestArchive_ && !archiveAnswer_); });
        }
    }

    {
        std::lock_guard lk(m_);
        tracker_.flush();
    }
    commitPending(true);
}

}  // namespace eqb
