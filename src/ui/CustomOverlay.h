#pragma once
#include <QPointer>
#include <QTimer>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/Engine.h"
#include "core/LevelStats.h"
#include "core/MobDrops.h"
#include "core/Store.h"
#include "ui/FloatingPanel.h"
#include "ui/WidgetData.h"
#include "ui/WidgetSpec.h"

class QMenu;

namespace eqb::ui {

class AlertCenter;
class CustomOverlays;
class OverlayEditor;

// One custom overlay: its widgets stacked top to bottom, floating over the game like the others.
class CustomOverlay : public FloatingPanel {
    Q_OBJECT
public:
    CustomOverlay(const widgets::Overlay& spec, AlertCenter& alerts, CustomOverlays& owner);
    const widgets::Overlay& spec() const { return spec_; }
    void setSpec(const widgets::Overlay& spec);
    void setData(const WidgetData* d);  // owned by CustomOverlays; repaints
    void countLines(const std::vector<FeedItem>& items);  // the counters
    int fitHeight() const;  // tall enough for every widget at its full size

protected:
    void paintEvent(QPaintEvent*) override;
    void addMenuItems(QMenu& menu, const QPoint& local) override;

private:
    // How tall a widget is drawn: its lists as long as what's in them, or (`full`) at their most.
    int heightOf(const widgets::Widget& w, int width, bool full) const;
    int shownRows(const widgets::Widget& w) const;
    void paintWidget(QPainter& p, const widgets::Widget& w, size_t index, QRect r);
    bool ticks() const;  // something on it counts down or tells the time

    widgets::Overlay spec_;
    AlertCenter& alerts_;
    CustomOverlays& owner_;
    const WidgetData* data_ = nullptr;
    QTimer frame_;
    struct Count {
        QString text;  // what it counted (a change starts again)
        int n = 0;
        qint64 last = 0;  // ms since the epoch
    };
    std::vector<ZoneMapCache> maps_;  // by widget index
    std::vector<Count> counts_;  // by widget index
};

// Every custom overlay: kept in the settings, shown and hidden from View > Custom Overlays, fed
// each tick, and edited in one dialog.
class CustomOverlays : public QObject {
    Q_OBJECT
public:
    CustomOverlays(Engine& engine, Store& db, AlertCenter& alerts, QWidget* window);
    ~CustomOverlays() override;

    void update(const Snapshot& s, bool dbChanged);
    // Widgets shown somewhere else (a phone): their data is worked out each tick with the overlays'.
    void setExtraWidgets(const QList<widgets::Widget>& list);
    const WidgetData& data() const { return data_; }
    void setCrawl(const CrawlTracker& crawl) { crawl_ = &crawl; }
    std::function<std::shared_ptr<const ZoneMap>(const std::string& zone, const std::string& logPath)> zoneMap;
    void fillMenu(QMenu* menu);  // View > Custom Overlays, rebuilt each time it opens
    void edit(const QString& id = {});
    void add(widgets::Overlay o, bool show);

    QList<widgets::Overlay> all() const;
    void setAll(const QList<widgets::Overlay>& all);  // the editor's changes, live
    bool shown(const QString& id) const;
    void setShown(const QString& id, bool on);
    void saveGeometry();
    void closeAll();  // quitting: where they are kept, and which were up, for next time
    void fit(const QString& id);
    // Screenshot runs: show a starter, fed, at a size.
    CustomOverlay* showForTest(const widgets::Overlay& o, QSize size);

private:
    void save(bool shownToo = true);  // the list, and which are shown (as they are now)
    void refeed();
    void feed(const Snapshot& s, bool dbChanged, const std::vector<CustomOverlay*>& to);
    QList<widgets::Widget> extra_;

    Engine& engine_;
    Store& db_;
    AlertCenter& alerts_;
    QWidget* window_;
    std::vector<CustomOverlay*> overlays_;
    QPointer<OverlayEditor> editor_;
    WidgetData data_;
    uint64_t feedSeq_ = 0;
    bool feedStarted_ = false;
    int64_t levelBuiltAt_ = -1, levelLog_ = 0;
    int64_t haulLog_ = 0;
    int64_t targetLog_ = 0;
    const CrawlTracker* crawl_ = nullptr;
    // What the zone's widgets were worked out for: again when it's another zone, or the gear moved.
    std::string namedZone_, huntZone_, mapZone_;
    int64_t namedLog_ = 0, zoneLog_ = 0, factionsFrom_ = 0;
    bool namedStale_ = true, huntStale_ = true;
    int64_t weekAt_ = 0;
    void feedNamed(const std::string& zone, int64_t logId);
    void feedHunt(const std::string& zone);
    Snapshot last_;
    bool haveLast_ = false;
};

}  // namespace eqb::ui
