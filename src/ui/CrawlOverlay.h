#pragma once
#include <QTimer>

#include "ui/CrawlTracker.h"
#include "ui/FloatingPanel.h"

namespace eqb::ui {

// The Dungeon Crawl checklist, floating over the game: rares still to kill, then the ones done.
class CrawlOverlay : public FloatingPanel {
    Q_OBJECT
public:
    explicit CrawlOverlay(CrawlTracker& tracker);

signals:
    void showOnMap(const QString& zone, const QString& mob);

protected:
    void paintEvent(QPaintEvent*) override;
    void addMenuItems(QMenu& menu, const QPoint& local) override;
    void menuDone() override;

private:
    void refresh();
    QString rowAt(const QPoint& local) const;

    CrawlTracker& tracker_;
    bool hideKilled_ = false;
    QTimer clock_;  // the time-left countdown, while visible
    std::vector<std::pair<QRect, QString>> rowRects_;
};

}  // namespace eqb::ui
