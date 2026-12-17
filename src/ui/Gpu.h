#pragma once
// Optional GPU drawing (Settings > Draw with the GPU): the maps, and later the charts and overlays,
// drawn by the graphics card through Qt's RHI - Vulkan on Linux (Wayland or X11), Metal on macOS,
// Direct3D on Windows - instead of on the CPU. Off by default; the CPU drawing is always there to
// fall back on (no GPU, a driver that won't start, screenshots, test runs).
#include <QObject>
#include <QString>
#include <QWidget>

#include <functional>

namespace eqb::ui::gpu {

// Built with GPU drawing (Qt 6.7+ with its shader tools); without it the setting is hidden.
bool compiledIn();
// The setting, unless a GPU view failed to start this session. EQB_GPU=1/0 overrides the setting.
bool enabled();
void setEnabled(bool on);
// A GPU view couldn't start (no driver, an error): everything goes back to the CPU for the rest of
// this session, and Settings says why.
void markFailed(const QString& why);
QString failure();
// Which graphics API this platform uses: "vulkan", "metal", "d3d11" (or "opengl", "d3d12", or
// whatever EQB_GPU_API names). For the settings' wording and the views.
QString apiName();

// Tells the views when the setting changes (they swap their drawing over live).
class Notifier : public QObject {
    Q_OBJECT
signals:
    void changed();
};
Notifier* notifier();

// A see-through layer over a GPU view: QPainter drawing (labels, readouts) composited on top.
// Mouse events go through it to the view underneath.
class PaintLayer : public QWidget {
public:
    explicit PaintLayer(QWidget* parent, std::function<void(QPainter&)> paint);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    std::function<void(QPainter&)> paint_;
};

}  // namespace eqb::ui::gpu
