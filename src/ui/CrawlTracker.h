#pragma once
#include <QObject>
#include <QString>

#include <map>
#include <string>
#include <vector>

#include "core/Crawl.h"
#include "core/Engine.h"
#include "core/Store.h"

namespace eqb::ui {

// Dungeon Crawl state for the UI: every run rebuilt from the log, and the checklist for the
// dungeon you're in. MainWindow feeds it each tick so the overlay stays live whichever tab is up.
class CrawlTracker : public QObject {
    Q_OBJECT
public:
    struct View {
        QString zone;            // as the log names it ("Befallen 4 (Refined)")
        std::string zoneKey;     // "befallen"
        bool inRun = false;      // a run of this dungeon is under way
        bool completed = false;  // ...and just finished
        int64_t start = 0, completedAt = 0;
        crawl::Checklist list;
    };

    explicit CrawlTracker(Store& db, QObject* parent = nullptr);
    void update(const Snapshot& s, bool dbChanged);

    const View& here() const { return here_; }
    // Your own corrections to the rare lists, by dungeon key.
    const std::map<std::string, std::vector<crawl::Override>>& overrides() const { return overrides_; }
    // The checklist for any dungeon; live only for the one you're in.
    View viewFor(const QString& zone) const;
    // Dungeons worth a checklist: ones you've completed crawls in or entered as an instance.
    std::vector<QString> dungeons() const;
    const std::vector<crawl::Run>& runs() const { return runs_; }
    const std::vector<crawl::Kill>& kills() const { return kills_; }
    // The motes and fragments you've looted, for what each crawl gave.
    std::vector<crawl::MoteLoot> moteLoot() const;
    // Forget this run's kills so far (the game doesn't log a crawl starting; you may know better).
    void startOver();
    // Your correction for a dungeon's list: `rare` adds a mob the data misses, or takes one off.
    void setRare(const QString& zone, const QString& mob, bool rare);

signals:
    void changed();

private:
    void reload(bool all);
    void rebuildHere();
    std::vector<crawl::WikiRare> wikiRares(const QString& zone) const;

    Store& db_;
    int64_t logId_ = 0, lastTs_ = 0, now_ = 0;
    QString zone_;
    std::vector<std::pair<int64_t, std::string>> zoneIns_, completions_, instances_;
    std::vector<crawl::Kill> kills_;
    std::vector<crawl::Run> runs_;
    std::map<std::string, int64_t> restart_;  // instance name -> "start over" time
    mutable std::map<std::string, std::vector<crawl::WikiRare>> wikiCache_;
    std::map<std::string, std::vector<crawl::Override>> overrides_;  // zone key -> your corrections
    void loadOverrides();
    View here_;
};

}  // namespace eqb::ui
