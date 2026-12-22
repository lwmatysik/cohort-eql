#pragma once
#include <vector>

#include "core/Crawl.h"
#include "ui/Pages.h"

class QComboBox;
class QPushButton;

namespace eqb::ui {

class CrawlTracker;

// Dungeon Crawl: the rare-kill checklist for the dungeon you're in (or any you've crawled), and
// every crawl you've completed.
class CrawlPage : public Page {
    Q_OBJECT
public:
    CrawlPage(CrawlTracker& tracker, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;
    QPushButton* overlayButton() const { return overlay_; }

signals:
    void showOnMap(const QString& zone, const QString& mob);

private:
    void refresh();
    void fillZones();

    CrawlTracker& tracker_;
    QComboBox* zone_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* hint_ = nullptr;
    QPushButton* restart_ = nullptr;
    QPushButton* overlay_ = nullptr;
    FnModel* items_ = nullptr;
    FnModel* history_ = nullptr;
    FnModel* others_ = nullptr;
    std::vector<crawl::Checklist::Other> otherRows_;
    QString viewZone() const;
    QString shown_;  // dungeon on display ("" = where you are)
    std::vector<crawl::Item> rows_;
    struct Done { int64_t at, took; QString zone; int rares, kills; QString motes; };
    std::vector<Done> done_;
    FnModel* moteModel_ = nullptr;
    std::vector<crawl::MoteRow> moteRows_;  // by dungeon and difficulty
};

}  // namespace eqb::ui
