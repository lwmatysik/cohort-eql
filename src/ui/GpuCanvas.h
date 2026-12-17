#pragma once
// Line drawings (map walls and lines, floors) drawn by the GPU into a picture the widget then shows
// like any other: Qt's RHI on Vulkan, Metal, Direct3D or OpenGL, rendering offscreen and reading
// the result back. Offscreen on purpose: a GPU widget inside the window (QRhiWidget) turns the whole
// window into a GPU-composited one, which made every other repaint in Cohort dearer. Built only
// with GPU drawing (EQB_GPU); see ui/Gpu.h for the setting.
#include <QColor>
#include <QImage>
#include <QMatrix4x4>
#include <QVector3D>

#include <memory>
#include <vector>

namespace eqb::ui {

class GpuCanvas {
public:
    // Position, colour; `dim` darkens it that many depth bands more (the 3D view's dim floor grid);
    // `a`, its opacity (blended over what's drawn already; the charts' area fills).
    struct Vertex { float x, y, z, r, g, b, dim, a = 1; };
    enum class Pass {
        Fill,       // triangles that hide what's behind them (pushed back a little, so their own
                    // outlines draw on top)
        Lines,      // lines hidden behind fills
        LinesOver,  // lines with no hiding: see-through drawings, 2D maps
        Flat,       // triangles drawn in order, no hiding: the charts (wide lines as thin quads)
    };
    struct Draw { Pass pass; quint32 first, count; };
    // Per frame. `bg` is the picture's ground (transparent for a layer to paint over something);
    // colours fade toward it with distance along `camFwd` from `camPos`, in `buckets`
    // steps out to `fog`, past which nothing's drawn (or, with clampFar, the last band); buckets 1
    // and no fog draws flat.
    struct Frame {
        QMatrix4x4 viewProj;  // world to clip space (OpenGL conventions; corrected per backend here)
        QVector3D camPos, camFwd{0, 0, 1};
        QColor bg = Qt::black;
        float fog = 1e30f;
        int buckets = 1;
        bool clampFar = false;
    };

    GpuCanvas();
    ~GpuCanvas();
    GpuCanvas(const GpuCanvas&) = delete;
    GpuCanvas& operator=(const GpuCanvas&) = delete;

    // The drawing: vertices and the draws over them. Sent to the GPU on the next render.
    void setMesh(std::vector<Vertex> verts, std::vector<Draw> draws);
    // The picture, `pixels` big (device pixels), with `samples` times multisampling (1: none).
    // A null image if the GPU couldn't draw it: the setting is then off for the session (see
    // gpu::markFailed) and the caller draws on the CPU.
    QImage render(QSize pixels, int samples, const Frame& f);
    // The graphics API and card ("Vulkan AMD Radeon ..."), for test runs.
    static QString device();

private:
    struct Res;
    std::unique_ptr<Res> r_;
    std::vector<Vertex> verts_;
    std::vector<Draw> draws_;
    bool meshDirty_ = true;
};

}  // namespace eqb::ui
