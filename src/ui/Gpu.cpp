#include "ui/Gpu.h"

#include <QPainter>

#include <cstdlib>
#include <cstring>

#include "ui/Util.h"

namespace eqb::ui::gpu {

namespace {
QString& failed() {
    static QString why;
    return why;
}
}  // namespace

bool compiledIn() {
#ifdef EQB_GPU
    return true;
#else
    return false;
#endif
}

bool enabled() {
    if (!compiledIn() || !failed().isEmpty()) return false;
    if (const char* e = std::getenv("EQB_GPU")) return std::strcmp(e, "0") != 0;
    return settings().value("Display/Gpu", false).toBool();
}

void setEnabled(bool on) {
    if (settings().value("Display/Gpu", false).toBool() == on) return;
    settings().setValue("Display/Gpu", on);
    emit notifier()->changed();
}

void markFailed(const QString& why) {
    if (!failed().isEmpty()) return;
    failed() = why.isEmpty() ? QObject::tr("the graphics driver didn't start") : why;
    qWarning("GPU drawing off for this session: %s", qPrintable(failed()));
    emit notifier()->changed();
}

QString failure() { return failed(); }

QString apiName() {
    if (const char* e = std::getenv("EQB_GPU_API")) return QString::fromLatin1(e).toLower();
#if defined(Q_OS_MACOS)
    return QStringLiteral("metal");
#elif defined(Q_OS_WIN)
    return QStringLiteral("d3d11");
#else
    return QStringLiteral("vulkan");
#endif
}

Notifier* notifier() {
    static Notifier n;
    return &n;
}

PaintLayer::PaintLayer(QWidget* parent, std::function<void(QPainter&)> paint) : QWidget(parent), paint_(std::move(paint)) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
}

void PaintLayer::paintEvent(QPaintEvent*) {
    QPainter p(this);
    if (paint_) paint_(p);
}

}  // namespace eqb::ui::gpu
