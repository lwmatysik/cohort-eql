#pragma once
// A GPU surface for line drawings: map walls and lines, floors, chart lines. Built only with GPU
// drawing (EQB_GPU); see ui/Gpu.h for the setting. Qt's RHI picks the API (Vulkan, Metal,
// Direct3D, OpenGL); one pair of shaders (src/ui/shaders/lines.*) serves them all.
#include <QColor>
#include <QMatrix4x4>
#include <QRhiWidget>
#include <QVector3D>

#include <functional>
#include <memory>
#include <vector>

class QRhiBuffer;
class QRhiGraphicsPipeline;
class QRhiShaderResourceBindings;

namespace eqb::ui {

class GpuView : public QRhiWidget {
    Q_OBJECT
public:
    // Position, colour; `a` darkens it a few depth bands more (the 3D view's dim floor grid).
    struct Vertex { float x, y, z, r, g, b, a; };
    enum class Pass {
        Fill,       // triangles that hide what's behind them (pushed back a little, so their own
                    // outlines draw on top)
        Lines,      // lines hidden behind fills
        LinesOver,  // lines with no hiding: see-through drawings, 2D maps, charts
    };
    struct Draw { Pass pass; quint32 first, count; };
    // Per frame. Colours fade toward `bg` with distance along `camFwd` from `camPos`, in `buckets`
    // steps out to `fog`, past which nothing's drawn; buckets 1 (and a huge fog) draws flat.
    struct Frame {
        QMatrix4x4 viewProj;  // world to clip space, before the RHI's own correction
        QVector3D camPos, camFwd{0, 0, 1};
        QColor bg = Qt::black;
        float fog = 1e30f;
        int buckets = 1;
        bool clampFar = false;  // past the fog: the dimmest band rather than nothing
    };

    explicit GpuView(QWidget* parent = nullptr);
    ~GpuView() override;
    // The drawing: vertices and the draws over them. Uploaded on the next frame.
    void setMesh(std::vector<Vertex> verts, std::vector<Draw> draws);
    // Asked at the start of every frame, with the size in device pixels; may call setMesh.
    std::function<Frame(QSize pixels)> frame;
    // The RHI's correction for this backend's clip space (y and depth conventions).
    QMatrix4x4 clipCorrection() const;
    int frames() const { return frames_; }  // drawn so far (test runs)
    QString device() const;                 // the graphics card and driver (test runs)

protected:
    void initialize(QRhiCommandBuffer* cb) override;
    void render(QRhiCommandBuffer* cb) override;
    void releaseResources() override;
    void showEvent(QShowEvent* e) override;

private:
    void makePipelines();
    void watch();
    bool drew_ = false;  // a frame got drawn: the driver works
    int frames_ = 0;
    std::vector<Vertex> verts_;
    std::vector<Draw> draws_;
    bool meshDirty_ = true;
    std::unique_ptr<QRhiBuffer> vbuf_, ubuf_;
    std::unique_ptr<QRhiShaderResourceBindings> srb_;
    std::unique_ptr<QRhiGraphicsPipeline> fill_, lines_, over_;
    int pipelineSamples_ = -1;
    const void* pipelineRp_ = nullptr;
};

// GPU drawing inside an ordinary widget: a GpuView filling it, and a see-through layer over that for
// what QPainter draws (labels, readouts). Both pass the mouse through to the widget, so its own
// event handling is unchanged. Destroying the host takes them away again (the widget then draws
// everything itself on the CPU).
class GpuHost : public QObject {
public:
    GpuHost(QWidget* owner, std::function<GpuView::Frame(GpuView&, QSize)> frame, std::function<void(QPainter&)> overlay,
            int samples = 1);
    ~GpuHost() override;
    GpuView* view() const { return view_; }
    void redraw();  // a new frame, and the layer painted again

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    QWidget* owner_;
    GpuView* view_;
    QWidget* layer_;
};

}  // namespace eqb::ui
