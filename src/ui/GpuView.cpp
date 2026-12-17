#include "ui/GpuView.h"

#include <QFile>
#include <QTimer>
#include <QWindow>
#include <rhi/qrhi.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ui/Gpu.h"

namespace eqb::ui {

namespace {
QShader loadShader(const char* name) {
    QFile f(QStringLiteral(":/shaders/%1.qsb").arg(QLatin1String(name)));
    return f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
}

// The uniform block, std140: mat4, then four vec4s.
struct Uniforms {
    float viewProj[16];
    float camPos[4];
    float camFwd[4];
    float bg[4];
    float params[4];  // fog, buckets, clamp past the fog
};
static_assert(sizeof(Uniforms) == 128);
}  // namespace

GpuView::GpuView(QWidget* parent) : QRhiWidget(parent) {
    const QString api = gpu::apiName();
    setApi(api == "metal"    ? Api::Metal
           : api == "d3d11"  ? Api::Direct3D11
           : api == "d3d12"  ? Api::Direct3D12
           : api == "opengl" ? Api::OpenGL
           : api == "null"   ? Api::Null
                             : Api::Vulkan);
    // A driver that won't start: back to the CPU, saying why.
    connect(this, &QRhiWidget::renderFailed, this, [] { gpu::markFailed(tr("the %1 graphics driver didn't start").arg(gpu::apiName())); });
}

GpuView::~GpuView() = default;

// Qt doesn't always say when a driver won't start (a missing Vulkan driver just leaves the widget
// blank), so: on screen a few seconds and not one frame drawn counts as failing too.
void GpuView::showEvent(QShowEvent* e) {
    QRhiWidget::showEvent(e);
    if (!drew_) QTimer::singleShot(4000, this, &GpuView::watch);
}

void GpuView::watch() {
    if (drew_ || !isVisible()) return;
    const QWindow* w = window()->windowHandle();
    if (!w || !w->isExposed()) {  // minimised or covered: nothing would be drawn anyway; look again later
        QTimer::singleShot(4000, this, &GpuView::watch);
        return;
    }
    gpu::markFailed(tr("the %1 graphics driver didn't draw anything").arg(gpu::apiName()));
}

void GpuView::setMesh(std::vector<Vertex> verts, std::vector<Draw> draws) {
    verts_ = std::move(verts);
    draws_ = std::move(draws);
    meshDirty_ = true;
}

QString GpuView::device() const {
    if (!rhi()) return QStringLiteral("none");
    return QStringLiteral("%1 %2").arg(QLatin1String(rhi()->backendName()), QString::fromUtf8(rhi()->driverInfo().deviceName));
}

QMatrix4x4 GpuView::clipCorrection() const { return rhi() ? rhi()->clipSpaceCorrMatrix() : QMatrix4x4(); }

void GpuView::initialize(QRhiCommandBuffer*) {
    if (!ubuf_) {
        ubuf_.reset(rhi()->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(Uniforms)));
        ubuf_->create();
        srb_.reset(rhi()->newShaderResourceBindings());
        srb_->setBindings({QRhiShaderResourceBinding::uniformBuffer(
            0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage, ubuf_.get())});
        srb_->create();
    }
    // New pipelines when what they draw into changed (multisampling, the render pass).
    if (!fill_ || pipelineSamples_ != sampleCount() || pipelineRp_ != renderTarget()->renderPassDescriptor()) makePipelines();
}

void GpuView::makePipelines() {
    const QShader vs = loadShader("lines.vert"), fs = loadShader("lines.frag");
    if (!vs.isValid() || !fs.isValid()) {
        gpu::markFailed(tr("its shaders are missing from this build"));
        return;
    }
    QRhiVertexInputLayout layout;
    layout.setBindings({QRhiVertexInputBinding(sizeof(Vertex))});
    layout.setAttributes({QRhiVertexInputAttribute(0, 0, QRhiVertexInputAttribute::Float3, 0),
                          QRhiVertexInputAttribute(0, 1, QRhiVertexInputAttribute::Float4, 3 * sizeof(float))});
    auto make = [&](QRhiGraphicsPipeline::Topology topo, bool depthTest, bool depthWrite, int bias) {
        std::unique_ptr<QRhiGraphicsPipeline> p(rhi()->newGraphicsPipeline());
        p->setShaderStages({{QRhiShaderStage::Vertex, vs}, {QRhiShaderStage::Fragment, fs}});
        p->setVertexInputLayout(layout);
        p->setShaderResourceBindings(srb_.get());
        p->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
        p->setSampleCount(sampleCount());
        p->setTopology(topo);
        p->setDepthTest(depthTest);
        p->setDepthWrite(depthWrite);
        p->setDepthOp(QRhiGraphicsPipeline::LessOrEqual);
        if (bias) {
            p->setDepthBias(bias);
            p->setSlopeScaledDepthBias(1.0f);
        }
        if (!p->create()) {
            gpu::markFailed(tr("its drawing pipeline couldn't be set up"));
            return std::unique_ptr<QRhiGraphicsPipeline>();
        }
        return p;
    };
    fill_ = make(QRhiGraphicsPipeline::Triangles, true, true, 2);
    lines_ = make(QRhiGraphicsPipeline::Lines, true, false, 0);
    over_ = make(QRhiGraphicsPipeline::Lines, false, false, 0);
    pipelineSamples_ = sampleCount();
    pipelineRp_ = renderTarget()->renderPassDescriptor();
}

void GpuView::render(QRhiCommandBuffer* cb) {
    drew_ = true;
    ++frames_;
    const QSize px = renderTarget()->pixelSize();
    const Frame f = frame ? frame(px) : Frame{};
    QRhiResourceUpdateBatch* u = rhi()->nextResourceUpdateBatch();
    if (meshDirty_ && !verts_.empty()) {
        const quint32 bytes = static_cast<quint32>(verts_.size() * sizeof(Vertex));
        if (!vbuf_ || vbuf_->size() < bytes) {
            vbuf_.reset(rhi()->newBuffer(QRhiBuffer::Static, QRhiBuffer::VertexBuffer, bytes));
            vbuf_->create();
        }
        u->uploadStaticBuffer(vbuf_.get(), 0, bytes, verts_.data());
    }
    meshDirty_ = false;
    Uniforms un{};
    const QMatrix4x4 mvp = clipCorrection() * f.viewProj;
    std::memcpy(un.viewProj, mvp.constData(), sizeof un.viewProj);
    un.camPos[0] = f.camPos.x(), un.camPos[1] = f.camPos.y(), un.camPos[2] = f.camPos.z();
    un.camFwd[0] = f.camFwd.x(), un.camFwd[1] = f.camFwd.y(), un.camFwd[2] = f.camFwd.z();
    un.bg[0] = static_cast<float>(f.bg.redF()), un.bg[1] = static_cast<float>(f.bg.greenF()), un.bg[2] = static_cast<float>(f.bg.blueF());
    un.bg[3] = 1;
    un.params[0] = f.fog;
    un.params[1] = static_cast<float>(std::max(1, f.buckets));
    un.params[2] = f.clampFar ? 1.0f : 0.0f;
    u->updateDynamicBuffer(ubuf_.get(), 0, sizeof un, &un);

    if (std::getenv("EQB_GPU_DEBUG")) {
        QVector4D p0 = verts_.empty() ? QVector4D() : mvp.map(QVector4D(verts_[verts_.size() / 2].x, verts_[verts_.size() / 2].y, verts_[verts_.size() / 2].z, 1));
        std::fprintf(stderr, "gpu: %s %dx%d samples %d verts %zu draws %zu pipes %d vbuf %d mid->clip %.2f %.2f %.2f %.2f fog %.0f\n",
                     rhi()->backendName(), px.width(), px.height(), sampleCount(), verts_.size(), draws_.size(), fill_ != nullptr, vbuf_ != nullptr,
                     p0.x(), p0.y(), p0.z(), p0.w(), f.fog);
    }
    cb->beginPass(renderTarget(), f.bg, {1.0f, 0}, u);
    if (fill_ && vbuf_ && !draws_.empty()) {
        const QRhiCommandBuffer::VertexInput input(vbuf_.get(), 0);
        QRhiGraphicsPipeline* bound = nullptr;
        for (const Draw& d : draws_) {
            if (d.count == 0) continue;
            QRhiGraphicsPipeline* p = d.pass == Pass::Fill ? fill_.get() : d.pass == Pass::Lines ? lines_.get() : over_.get();
            if (p != bound) {
                cb->setGraphicsPipeline(p);
                // After the pipeline: Vulkan and Metal take the viewport as part of its state.
                cb->setViewport({0, 0, static_cast<float>(px.width()), static_cast<float>(px.height())});
                cb->setShaderResources(srb_.get());
                cb->setVertexInput(0, 1, &input);
                bound = p;
            }
            cb->draw(d.count, 1, d.first, 0);
        }
    }
    cb->endPass();
}

GpuHost::GpuHost(QWidget* owner, std::function<GpuView::Frame(GpuView&, QSize)> frame, std::function<void(QPainter&)> overlay,
                 int samples)
    : QObject(owner), owner_(owner) {
    view_ = new GpuView(owner);
    view_->setAttribute(Qt::WA_TransparentForMouseEvents);
    view_->setFocusPolicy(Qt::NoFocus);
    view_->setSampleCount(samples);
    view_->frame = [this, f = std::move(frame)](QSize px) { return f(*view_, px); };
    layer_ = new gpu::PaintLayer(owner, std::move(overlay));
    view_->setGeometry(owner->rect());
    layer_->setGeometry(owner->rect());
    view_->show();
    layer_->show();
    layer_->raise();
    owner->installEventFilter(this);
}

GpuHost::~GpuHost() {
    owner_->removeEventFilter(this);
    // Later: this may be going away from inside the GPU view's own drawing (a failed driver).
    view_->hide(), layer_->hide();
    view_->deleteLater(), layer_->deleteLater();
}

void GpuHost::redraw() {
    view_->update();
    layer_->update();
}

bool GpuHost::eventFilter(QObject* o, QEvent* e) {
    if (o == owner_ && e->type() == QEvent::Resize) view_->setGeometry(owner_->rect()), layer_->setGeometry(owner_->rect());
    return false;
}

void GpuView::releaseResources() {
    fill_.reset();
    lines_.reset();
    over_.reset();
    srb_.reset();
    ubuf_.reset();
    vbuf_.reset();
    pipelineSamples_ = -1;
    pipelineRp_ = nullptr;
    meshDirty_ = true;
}

}  // namespace eqb::ui
