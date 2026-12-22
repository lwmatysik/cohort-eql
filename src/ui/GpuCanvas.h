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
    // `a`, its opacity (blended over what's drawn already; the charts' area fills); `w`, a line's
    // width in device pixels with smooth lines (0: the frame's lineWidth; taken from a line's
    // first end).
    struct Vertex { float x, y, z, r, g, b, dim, a = 1, w = 0; };
    enum class Pass {
        Fill,       // triangles that hide what's behind them (pushed back a little, so their own
                    // outlines draw on top)
        Lines,      // lines hidden behind fills
        LinesOver,  // lines with no hiding: see-through drawings, 2D maps
        Flat,       // triangles drawn in order, no hiding: the charts (wide lines as thin quads)
        LinesOnce,  // see-through lines, each pixel covered once per z: with smooth lines, a
                    // translucent polyline's joins don't show darker (give each polyline its own
                    // z, nearer than the one before); otherwise as LinesOver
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
        // Lines (the Lines, LinesOver and LinesOnce passes) as smooth strips, `lineWidth` device
        // pixels wide unless a vertex says otherwise; otherwise the card's one-pixel lines.
        bool smoothLines = false;
        float lineWidth = 1;
        // A phosphor glow around what's brighter than bg, this strong (0: none).
        float glow = 0;
        // Smooth lines shorter than this on screen fade out (device pixels; 0: none). The 3D view's
        // far-off detail packs into sub-pixel scraps: a hatching that shimmers as the camera moves.
        float minLength = 0;
    };

    GpuCanvas();
    ~GpuCanvas();
    GpuCanvas(const GpuCanvas&) = delete;
    GpuCanvas& operator=(const GpuCanvas&) = delete;

    // The drawing: vertices and the draws over them. Sent to the GPU on the next render.
    void setMesh(std::vector<Vertex> verts, std::vector<Draw> draws);
    // Whether render() with smooth lines on or off needs setMesh() first: nothing's been set, or
    // what's on the GPU is for the other kind of lines or a device that's gone. (The vertices aren't
    // kept here once they're uploaded: a big zone's are 20 MB.)
    bool needsMesh(bool smoothLines) const;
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
    bool meshSet_ = false;    // there's a mesh: in verts_, or uploaded
    bool meshDirty_ = false;  // it's in verts_, to upload
    bool meshSmooth_ = false; // what was uploaded has its lines as smooth strips
    // Where each draw (by draws_ index) is on the GPU, first and count: vertices of the vertex
    // buffer, or instances - one a line - of the smooth lines' buffer.
    std::vector<std::pair<quint32, quint32>> at_;
};

}  // namespace eqb::ui
