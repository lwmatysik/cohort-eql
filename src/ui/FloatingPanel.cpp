#include "ui/FloatingPanel.h"

#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QGuiApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QWindow>

#include "ui/Util.h"

namespace eqb::ui {

namespace {
std::vector<FloatingPanel*>& panels() {
    static std::vector<FloatingPanel*> p;
    return p;
}
bool quitting = false;
bool allAway = false;

// A quit (QApplication::quit, the desktop's) reaches the application object before its windows
// are closed: noted, so their closing isn't taken for you putting them away.
class QuitWatch : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* watched, QEvent* e) override {
        if (watched == QCoreApplication::instance() && e->type() == QEvent::Quit) quitting = true;
        return false;
    }
};
}  // namespace

void FloatingPanel::setQuitting() { quitting = true; }

void FloatingPanel::watchForQuit() {
    static bool once = false;
    if (once || !qApp) return;
    once = true;
    qApp->installEventFilter(new QuitWatch(qApp));
    // A logout asks for this, then closes every window.
    QObject::connect(qApp, &QGuiApplication::commitDataRequest, qApp, [] { quitting = true; });
}

bool FloatingPanel::away() { return allAway; }

void FloatingPanel::setAway(bool on) {
    if (on == allAway) return;
    allAway = on;
    for (FloatingPanel* p : panels()) {
        if (!p->shown_) continue;
        const QPoint at = p->pos();
        p->QWidget::setVisible(!on);
        // Some window managers place a window afresh each time it's shown.
        if (!on && p->placement_ == platform::OverlayMode::Positioned && p->pos() != at) p->move(at);
    }
}

bool FloatingPanel::inUse() {
    if (QApplication::activePopupWidget()) return true;
    return std::any_of(panels().begin(), panels().end(), [](const FloatingPanel* p) { return p->isVisible() && p->drag_ != Drag::None; });
}

void FloatingPanel::setVisible(bool on) {
    shown_ = on;
    QWidget::setVisible(on && !allAway);
}

bool FloatingPanel::clickThrough() { return settings().value("Overlays/ClickThrough", false).toBool(); }

void FloatingPanel::setClickThrough(bool on) {
    settings().setValue("Overlays/ClickThrough", on);
    for (FloatingPanel* p : panels()) p->applyClickThrough();
}

void FloatingPanel::applyClickThrough() {
    const bool on = clickThrough() && !needsClicks();
    // On a live window the platform window takes the flag (Wayland: an empty input region; X11:
    // input-transparent); the widget's own copy follows without recreating it.
    overrideWindowFlags(on ? windowFlags() | Qt::WindowTransparentForInput : windowFlags() & ~Qt::WindowTransparentForInput);
    if (QWindow* w = windowHandle()) w->setFlag(Qt::WindowTransparentForInput, on);
    setAttribute(Qt::WA_TransparentForMouseEvents, on);
}

FloatingPanel::~FloatingPanel() { std::erase(panels(), this); }

FloatingPanel::FloatingPanel(const QString& key, const QString& windowTitle, QSize defaultSize, QPoint defaultPos)
    : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool),
      key_(key),
      placement_(platform::overlayMode()) {
    setWindowTitle(windowTitle);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setMouseTracking(true);  // resize-grip cursor

    QSettings& cfg = settings();
    opacity_ = cfg.value(key_ + "/Opacity", 220).toInt();
    locked_ = cfg.value(key_ + "/Locked", false).toBool();
    resize(cfg.value(key_ + "/W", defaultSize.width()).toInt(), cfg.value(key_ + "/H", defaultSize.height()).toInt());

    switch (placement_) {
        case platform::OverlayMode::Positioned: {
            QPoint p(cfg.value(key_ + "/X", defaultPos.x()).toInt(), cfg.value(key_ + "/Y", defaultPos.y()).toInt());
            if (QGuiApplication::screenAt(p)) move(p);
            break;
        }
        case platform::OverlayMode::Layer:
            // Wayland: an overlay-layer surface. Its position is a margin from the output's corner,
            // and the compositor keeps it above everything, fullscreen games included.
            margin_ = clampToScreen(QPoint(cfg.value(key_ + "/MarginX", defaultPos.x()).toInt(),
                                           cfg.value(key_ + "/MarginY", defaultPos.y()).toInt()));
            platform::makeOverlayLayer(this, margin_);
            windowHandle()->installEventFilter(this);  // to see frame callbacks (UpdateRequest)
            break;
        case platform::OverlayMode::Managed:
            break;  // the compositor decides where it goes
    }
    panels().push_back(this);
    if (clickThrough()) QMetaObject::invokeMethod(this, [this] { applyClickThrough(); }, Qt::QueuedConnection);  // (after the subclass is built)
}

QPoint FloatingPanel::clampToScreen(QPoint m) const {
    if (const QScreen* sc = screen()) {
        m.setX(std::min(m.x(), sc->geometry().width() - width()));
        m.setY(std::min(m.y(), sc->geometry().height() - height()));
    }
    return QPoint(std::max(0, m.x()), std::max(0, m.y()));
}

int FloatingPanel::headerHeight() const { return fontMetrics().height() + 8; }

bool FloatingPanel::inGrip(const QPoint& p) const { return p.x() > width() - 14 && p.y() > height() - 14; }

void FloatingPanel::setHeader(const QString& title, const QString& right, bool live) {
    if (title == title_ && right == right_ && live == live_) return;
    title_ = title;
    right_ = right;
    live_ = live;
    update();
}

void FloatingPanel::saveGeometry() {
    QSettings& cfg = settings();
    if (placement_ == platform::OverlayMode::Positioned) {
        cfg.setValue(key_ + "/X", pos().x());
        cfg.setValue(key_ + "/Y", pos().y());
    } else if (placement_ == platform::OverlayMode::Layer) {
        cfg.setValue(key_ + "/MarginX", margin_.x());
        cfg.setValue(key_ + "/MarginY", margin_.y());
    }
    cfg.setValue(key_ + "/W", width());
    cfg.setValue(key_ + "/H", height());
    cfg.setValue(key_ + "/Opacity", opacity_);
    cfg.setValue(key_ + "/Locked", locked_);
}

void FloatingPanel::paintEvent(QPaintEvent*) {
    const qreal dpr = devicePixelRatioF();
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8|%9")
                            .arg(width())
                            .arg(height())
                            .arg(dpr)
                            .arg(opacity_)
                            .arg(live_)
                            .arg(locked_)
                            .arg(font().key(), title_, right_);
    if (key != chromeKey_ || chrome_.isNull()) {
        chrome_ = QPixmap((QSizeF(size()) * dpr).toSize());
        chrome_.setDevicePixelRatio(dpr);
        chrome_.fill(Qt::transparent);
        QPainter cp(&chrome_);
        cp.setFont(font());
        paintChrome(cp);
        chromeKey_ = key;
    }
    QPainter p(this);
    p.drawPixmap(0, 0, chrome_);
}

void FloatingPanel::paintChrome(QPainter& p) {
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(QColor(60, 66, 78, std::min(255, opacity_ + 20)));
    p.setBrush(QColor(18, 20, 24, opacity_));
    p.drawRoundedRect(r, 6, 6);

    // Header strip.
    const int hh = headerHeight();
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(34, 38, 46, std::min(255, opacity_ + 20)));
    QPainterPath path;
    path.addRoundedRect(QRectF(1, 1, width() - 2, hh), 5, 5);
    path.addRect(QRectF(1, hh / 2.0, width() - 2, hh / 2.0));
    p.drawPath(path.simplified());

    QFont f = font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() * 0.9);
    p.setFont(f);
    const QFontMetrics fm(f);
    const int rw = fm.horizontalAdvance(right_);
    p.setPen(QColor(150, 156, 168));
    p.drawText(QRect(width() - rw - 8, 0, rw, hh), Qt::AlignVCenter | Qt::AlignRight, right_);
    p.setPen(live_ ? QColor(235, 235, 235) : QColor(190, 194, 204));
    p.drawText(QRect(8, 0, width() - rw - 20, hh), Qt::AlignVCenter | Qt::AlignLeft,
               fm.elidedText(title_, Qt::ElideRight, std::max(0, width() - rw - 20)));

    // Resize grip.
    if (!locked_) {
        p.setPen(QPen(QColor(120, 126, 138, 200), 1));
        for (int i = 4; i <= 10; i += 3) p.drawLine(width() - 3, height() - i, width() - i, height() - 3);
    }
}

void FloatingPanel::mousePressEvent(QMouseEvent* e) {
    const QPoint local = e->position().toPoint();
    if (e->button() == Qt::RightButton) {
        showMenu(e->globalPosition().toPoint(), local);
        return;
    }
    if (e->button() != Qt::LeftButton || locked_) return;
    const bool grip = inGrip(local);

    if (placement_ != platform::OverlayMode::Layer && windowHandle()) {
        // X11, Windows, macOS and plain Wayland: let the window manager run the move/resize.
        bool ok = grip ? windowHandle()->startSystemResize(Qt::BottomEdge | Qt::RightEdge) : windowHandle()->startSystemMove();
        if (ok) return;
        if (placement_ == platform::OverlayMode::Managed) return;  // nothing else is allowed there
    }
    // Layer surfaces (and the rare WM without system moves): drive it ourselves.
    drag_ = grip ? Drag::Resize : Drag::Move;
    dragLocal_ = local;
    dragGlobal_ = e->globalPosition().toPoint();
    startPos_ = pos();
    startSize_ = size();
}

void FloatingPanel::mouseMoveEvent(QMouseEvent* e) {
    const QPoint local = e->position().toPoint();
    setCursor(!locked_ && (inGrip(local) || drag_ == Drag::Resize) ? Qt::SizeFDiagCursor : Qt::ArrowCursor);
    if (drag_ == Drag::None) return;

    if (drag_ == Drag::Resize) {
        // The top-left corner stays put while resizing, so local coordinates stay meaningful.
        const QPoint d = local - dragLocal_;
        resize(std::max(160, startSize_.width() + d.x()), std::max(80, startSize_.height() + d.y()));
    } else if (placement_ == platform::OverlayMode::Layer) {
        // Pointer coordinates are relative to wherever the compositor last put the surface. After
        // moving it, wait for that frame to be shown before trusting them again; then the offset
        // from the press point is exactly how far the pointer has travelled since.
        if (awaitingFrame_ && frameWait_.elapsed() < 150) return;
        const QPoint d = local - dragLocal_;
        if (d.isNull()) return;
        const QPoint m = clampToScreen(margin_ + d);  // the compositor clamps to the output; so must we
        if (m == margin_) return;
        margin_ = m;
        platform::setLayerMargin(this, margin_);
        awaitingFrame_ = true;
        frameWait_.start();
        repaint();                        // commit now; LayerShellQt only queues the margin
        windowHandle()->requestUpdate();  // UpdateRequest arrives once that frame is on screen
    } else {
        move(startPos_ + (e->globalPosition().toPoint() - dragGlobal_));
    }
}

void FloatingPanel::mouseReleaseEvent(QMouseEvent*) {
    if (drag_ != Drag::None) saveGeometry();
    drag_ = Drag::None;
    awaitingFrame_ = false;
}

bool FloatingPanel::eventFilter(QObject* watched, QEvent* e) {
    if (watched == windowHandle() && e->type() == QEvent::UpdateRequest) awaitingFrame_ = false;
    return QWidget::eventFilter(watched, e);
}

void FloatingPanel::closeEvent(QCloseEvent* e) {
    saveGeometry();
    if (quitting) {  // Cohort's closing, not you: it stays on for next time (and doesn't hold up the quit)
        e->accept();
        return;
    }
    hide();
    e->ignore();
    emit hidden();
}

void FloatingPanel::showMenu(const QPoint& globalPos, const QPoint& local) {
    QMenu menu(this);
    addMenuItems(menu, local);
    if (!menu.isEmpty()) menu.addSeparator();
    QAction* lock = menu.addAction(tr("Lock position"), this, [this] { locked_ = !locked_; });
    if (!needsClicks())
        menu.addAction(tr("Click through to the game"), this, [] { setClickThrough(true); })
            ->setToolTip(tr("Every overlay lets the mouse through; turn it off from Cohort's View menu"));
    lock->setCheckable(true);
    lock->setChecked(locked_);
    QMenu* op = menu.addMenu(tr("Opacity"));
    auto* ops = new QActionGroup(op);
    for (int level : {255, 230, 200, 170, 140, 110, 80}) {
        QAction* a = op->addAction(QString("%1%").arg(level * 100 / 255), this, [this, level] { opacity_ = level; });
        a->setCheckable(true);
        a->setChecked(opacity_ == level);
        ops->addAction(a);
    }
    if (placement_ == platform::OverlayMode::Managed) {
        menu.addSeparator();
        menu.addAction(tr("Always-on-top needs layer-shell on Wayland;"))->setEnabled(false);
        menu.addAction(tr("start with EQB_FORCE_X11=1 to use XWayland"))->setEnabled(false);
    }
    menu.addSeparator();
    menu.addAction(tr("Hide"), this, [this] { close(); });
    if (menu.exec(globalPos)) {
        saveGeometry();
        update();
        menuDone();
    }
}

}  // namespace eqb::ui
