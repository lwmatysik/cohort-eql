#include "ui/CrawlTracker.h"

#include <QDateTime>

#include <algorithm>

#include "core/Knowledge.h"
#include "ui/Util.h"

namespace eqb::ui {

CrawlTracker::CrawlTracker(Store& db, QObject* parent) : QObject(parent), db_(db) {}

void CrawlTracker::reload(bool all) {
    if (all) {
        zoneIns_.clear();
        completions_.clear();
        instances_.clear();
        kills_.clear();
        lastTs_ = 0;
    } else {
        // Rows from the last second may have been split across commits: drop and re-read it.
        auto cut = [&](auto& v, auto tsOf) {
            while (!v.empty() && tsOf(v.back()) >= lastTs_) v.pop_back();
        };
        cut(zoneIns_, [](const auto& e) { return e.first; });
        cut(completions_, [](const auto& e) { return e.first; });
        cut(instances_, [](const auto& e) { return e.first; });
        cut(kills_, [](const crawl::Kill& k) { return k.ts; });
    }
    if (!logId_) return;
    const auto ev = db_.crawlEvents(logId_, lastTs_ - 1);
    for (const auto& z : ev.zoneIns) zoneIns_.push_back(z), lastTs_ = std::max(lastTs_, z.first);
    for (const auto& c : ev.completions) completions_.push_back(c), lastTs_ = std::max(lastTs_, c.first);
    for (const auto& c : ev.instances) instances_.push_back(c), lastTs_ = std::max(lastTs_, c.first);
    for (const auto& k : ev.kills) kills_.push_back({k.ts, k.zone, k.mob, k.killer}), lastTs_ = std::max(lastTs_, k.ts);
    runs_ = crawl::runs(zoneIns_, kills_, completions_, instances_);
}

void CrawlTracker::update(const Snapshot& s, bool dbChanged) {
    const bool logChanged = s.status.logId != logId_;
    const QString zone = U(s.session.zone);
    // While live, "now" is the clock; while importing history, the log's own time.
    now_ = s.status.catchingUp ? s.session.lastTs : std::max<int64_t>(s.session.lastTs, QDateTime::currentSecsSinceEpoch());
    if (!logChanged && !dbChanged && zone == zone_) {
        return;
    }
    if (logChanged) {
        logId_ = s.status.logId;
        restart_.clear();
        loadOverrides();
    }
    zone_ = zone;
    reload(logChanged);
    rebuildHere();
    emit changed();
}

std::vector<crawl::WikiRare> CrawlTracker::wikiRares(const QString& zone) const {
    const std::string key = Knowledge::zoneKey(S(zone));
    auto it = wikiCache_.find(key);
    if (it != wikiCache_.end()) return it->second;
    std::vector<crawl::WikiRare> out;
    const auto ids = knowledge().zonesFor(S(zone));
    if (!ids.empty())
        for (const auto& m : knowledge().mobsIn(ids.front()))
            if (m.rare) out.push_back({m.name, m.level});
    wikiCache_[key] = out;
    return out;
}

CrawlTracker::View CrawlTracker::viewFor(const QString& zone) const {
    View v;
    v.zone = zone;
    v.zoneKey = Knowledge::zoneKey(S(zone));
    const std::string raw = S(zone);
    // The run in progress here, if this is where you are (or the one that just finished).
    const crawl::Run* live = nullptr;
    if (zone == zone_)
        for (auto it = runs_.rbegin(); it != runs_.rend(); ++it)
            if (it->zone == raw) {
                // In progress (however long it's taken), or finished in the last quarter hour.
                if (!it->completed || now_ - it->completedAt < 15 * 60) live = &*it;
                break;
            }
    crawl::Run trimmed;
    if (live) {
        auto r = restart_.find(raw);
        if (r != restart_.end() && r->second > live->start) {  // "start over": only kills since then
            trimmed = *live;
            trimmed.start = r->second;
            trimmed.kills.clear();
            for (size_t i : live->kills)
                if (kills_[i].ts >= r->second) trimmed.kills.push_back(i);
            live = &trimmed;
        }
        v.inRun = true;
        v.completed = live->completed;
        v.start = live->start;
        v.completedAt = live->completedAt;
    }
    auto ov = overrides_.find(v.zoneKey);
    v.list = crawl::checklist(v.zoneKey, wikiRares(zone), runs_, kills_, live,
                              ov == overrides_.end() ? std::vector<crawl::Override>{} : ov->second);
    return v;
}

void CrawlTracker::rebuildHere() { here_ = zone_.isEmpty() ? View{} : viewFor(zone_); }

std::vector<crawl::MoteLoot> CrawlTracker::moteLoot() const {
    std::vector<crawl::MoteLoot> out;
    if (logId_)
        for (auto& [ts, zone, item, qty] : db_.moteLoot(logId_)) out.push_back({ts, std::move(zone), std::move(item), qty});
    return out;
}

std::vector<QString> CrawlTracker::dungeons() const {
    // One entry per dungeon (by key), named as you last saw it.
    std::map<std::string, QString> byKey;
    auto add = [&](const std::string& zone) { byKey[Knowledge::zoneKey(zone)] = U(zone); };
    for (const auto& r : runs_)
        if (r.completed) add(r.zone);
    for (const auto& z : zoneIns_)  // instances: "Befallen 4 (Refined)", "Plane of Hate - Solo"
        if (!z.second.empty() && (z.second.back() == ')' || z.second.find(" - ") != std::string::npos)) add(z.second);
    if (!zone_.isEmpty()) add(S(zone_));
    std::vector<QString> out;
    for (auto& [k, v] : byKey) out.push_back(v);
    std::sort(out.begin(), out.end(), [](const QString& a, const QString& b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
    return out;
}

void CrawlTracker::loadOverrides() {
    overrides_.clear();
    for (const auto& [zone, name, include] : db_.crawlOverrides()) overrides_[zone].push_back({name, include});
}

void CrawlTracker::setRare(const QString& zone, const QString& mob, bool rare) {
    const std::string zoneKey = Knowledge::zoneKey(S(zone)), name = S(mob);
    db_.setCrawlOverride(zoneKey, crawl::nameKey(name), name, rare);
    loadOverrides();
    rebuildHere();
    emit changed();
}

void CrawlTracker::startOver() {
    if (zone_.isEmpty()) return;
    restart_[S(zone_)] = now_;
    rebuildHere();
    emit changed();
}

}  // namespace eqb::ui
