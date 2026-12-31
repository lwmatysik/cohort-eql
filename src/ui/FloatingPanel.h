#pragma once
#include <QElapsedTimer>
#include <QPixmap>
#include <QWidget>

#include "ui/Platform.h"

class QMenu;

namespace eqb::ui {

// A small, frameless, always-on-top panel to park over the game: the floating meter and the
// crawl checklist. Drag anywhere to move, drag the bottom-right corner to resize, right-click for
// options. On Wayland it's a layer-shell overlay (above fullscreen games); elsewhere a
// stays-on-top tool window. The background is translucent per pixel, so opacity works everywhere.
// Position, size, opacity and lock are saved under the settings group `key`.
class FloatingPanel : public QWidget {
    Q_OBJECT
public:
    FloatingPanel(const QString& key, const QString& windowTitle, QSize defaultSize, QPoint defaultPos);
    ~FloatingPanel() override;
    void saveGeometry();

    // Open, as far as you're concerned: isVisible() is false too while the overlays are away.
    bool shown() const { return shown_; }
    void setVisible(bool on) override;
    // Every overlay out of the way (the game's minimized, say) and back again. Not the same as you
    // closing them: they stay shown(), keep counting, and one opened meanwhile appears on the way back.
    static void setAway(bool on);
    static bool away();
    static bool inUse();  // one's being dragged, or has its menu open

    // Click-through: every overlay lets the mouse pass to the game beneath (no dragging, menus or
    // tooltips then); turned off from the main window's View menu.
    static bool clickThrough();
    static void setClickThrough(bool on);

    // Cohort is closing (its window closed, a quit, a logout): the panels it closes on the way out
    // stay "shown" in the settings, to come back next time. Only you putting one away (Hide, or
    // closing it yourself) is `hidden`. watchForQuit() catches a quit or logout; call it once.
    static void setQuitting();
    static void watchForQuit();

signals:
    void hidden();

protected:
    int headerHeight() const;
    // The header strip's text: a title on the left (bright when `live`), a summary on the right.
    void setHeader(const QString& title, const QString& right, bool live);
    // Subclasses add their own items above the shared ones (lock, opacity, hide).
    virtual void addMenuItems(QMenu& menu, const QPoint& local) {
        (void)menu;
        (void)local;
    }
    virtual void menuDone() {}
    virtual bool needsClicks() const { return false; }  // stays clickable when the others click through
    void applyClickThrough();
    int opacity() const { return opacity_; }

    void paintEvent(QPaintEvent*) override;  // background, header, grip; subclasses paint after
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void closeEvent(QCloseEvent*) override;
    bool eventFilter(QObject* watched, QEvent* e) override;

private:
    bool inGrip(const QPoint& p) const;
    QPoint clampToScreen(QPoint margin) const;
    void showMenu(const QPoint& globalPos, const QPoint& local);

    void paintChrome(QPainter& p);  // the panel's ground, header and grip

    QString key_, title_, right_;
    // The chrome as last drawn, and what it was drawn for: the overlays repaint up to ten times a
    // second while something fades, and the antialiased rounded panel is the dear part of that.
    QPixmap chrome_;
    QString chromeKey_;
    bool live_ = false;
    bool shown_ = false;
    bool locked_ = false;
    int opacity_ = 220;
    platform::OverlayMode placement_;
    QPoint margin_;  // Layer mode: offset from the output's top-left corner
    enum class Drag { None, Move, Resize } drag_ = Drag::None;
    QPoint dragLocal_, dragGlobal_, startPos_;
    QSize startSize_;
    // Layer mode: a margin change only takes effect when the compositor shows the next frame,
    // and pointer coordinates stay relative to the old position until then.
    bool awaitingFrame_ = false;
    QElapsedTimer frameWait_;
};

}  // namespace eqb::ui
