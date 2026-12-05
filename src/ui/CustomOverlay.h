#pragma once
#include <QPointer>
#include <QTimer>

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/Engine.h"
#include "core/LevelStats.h"
#include "core/MobDrops.h"
#include "core/Store.h"
#include "ui/FloatingPanel.h"
#include "ui/WidgetSpec.h"

class QMenu;

namespace eqb::ui {

class AlertCenter;
class CustomOverlays;
class OverlayEditor;

// What the widgets draw from, worked out once a tick for every custom overlay.
struct WidgetData {
    Snapshot snap;
    EncounterPtr fight;                      // the one going on, else the last
    bool live = false;                       // `fight` is still going
    std::optional<LevelStats::Now> level;    // when a widget wants it
    std::vector<Store::LootRow> loot;        // newest first
    // Plat and motes, for "session" and "today" (whichever a widget wants).
    struct Haul {
        int64_t since = 0;
        int64_t copper = 0;
        std::vector<std::pair<std::string, int64_t>> coin;   // by source, most first
        std::vector<std::pair<std::string, int64_t>> motes;  // "Mote of Lesser Potential" -> 3 (and fragments)
    };
    std::map<QString, Haul> haul;
    // Your target: the mob you're fighting, or the one you /considered since; what it drops.
    struct Drop {
        MobDrop d;
        bool hunt = false, upgrade = false;  // on your treasure hunt; better than what you wear
    };
    std::string target;
    bool targetConsidered = false;  // from a /consider (else the fight)
    int64_t targetKills = 0;
    std::vector<Drop> drops;
};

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
    Snapshot last_;
    bool haveLast_ = false;
};

}  // namespace eqb::ui
