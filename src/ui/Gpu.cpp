#include "ui/Gpu.h"

#include <QFile>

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

namespace {
bool option(const char* key, bool fallback) { return settings().value(QLatin1String(key), fallback).toBool(); }
void setOption(const char* key, bool fallback, bool on) {
    if (option(key, fallback) == on) return;
    settings().setValue(QLatin1String(key), on);
    emit notifier()->changed();
}
}  // namespace

bool smoothEdges() { return option("Display/GpuSmoothEdges", true); }
void setSmoothEdges(bool on) { setOption("Display/GpuSmoothEdges", true, on); }
bool smoothLines() { return option("Display/GpuSmoothLines", true); }
void setSmoothLines(bool on) { setOption("Display/GpuSmoothLines", true, on); }
bool glow() { return option("Display/GpuGlow", false); }
void setGlow(bool on) { setOption("Display/GpuGlow", false, on); }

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

#ifndef EQB_GPU
int selfTest(const QString& outFile) {
    QFile f(outFile);
    if (f.open(QIODevice::WriteOnly | QIODevice::Text)) f.write("FAIL: built without GPU drawing\n");
    return 1;
}
#endif

Notifier* notifier() {
    static Notifier n;
    return &n;
}

}  // namespace eqb::ui::gpu
