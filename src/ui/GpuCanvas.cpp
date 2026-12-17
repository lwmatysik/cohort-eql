#include "ui/GpuCanvas.h"

#include <QCoreApplication>
#include <QFile>
#include <QOffscreenSurface>
#include <QTimer>
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>
// The backends this Qt was built with (and, for Vulkan, whose headers are here).
#if QT_CONFIG(vulkan) && __has_include(<vulkan/vulkan.h>)
#define EQB_RHI_VULKAN 1
#include <QVulkanInstance>
#endif

#include <cstring>
#if defined(__GLIBC__)
#include <malloc.h>
#endif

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

// One GPU device for every canvas, made the first time one draws. Its resources are released
// before it goes (the canvases' own, via their destructors; whatever's left when Cohort quits).
struct Device {
#ifdef EQB_RHI_VULKAN
    std::unique_ptr<QVulkanInstance> vulkan;
#endif
    std::unique_ptr<QOffscreenSurface> glSurface;
    std::unique_ptr<QRhi> rhi;
    QShader vs, fs;
    bool tried = false;
    int canvases = 0;  // alive; with none for a while the device goes too (the driver's memory)
    QTimer* idle = nullptr;

    void release() {
        if (qEnvironmentVariableIsSet("EQB_GPU_DEBUG") && rhi) qInfo("gpu: device released");
        rhi.reset();
        glSurface.reset();
#ifdef EQB_RHI_VULKAN
        vulkan.reset();
#endif
        tried = false;  // made again when a canvas next draws
#if defined(__GLIBC__)
        malloc_trim(0);  // what the driver freed, back to the system rather than kept for later
#endif
    }
    ~Device() {
        // Static teardown, after the application (and its platform, which GL and Vulkan need to
        // let go) may be gone: leave it to the OS rather than crash on the way out.
        if (!QCoreApplication::instance()) {
            (void)rhi.release();
            (void)glSurface.release();
#ifdef EQB_RHI_VULKAN
            (void)vulkan.release();
#endif
        }
    }
};

Device& gpuDevice() {
    static Device d;
    return d;
}

QRhi* rhi() {
    Device& d = gpuDevice();
    if (d.tried) return d.rhi.get();
    d.tried = true;
    const QString api = gpu::apiName();
    QRhi::Flags flags;
    if (qEnvironmentVariableIsSet("EQB_GPU_DEBUG")) flags |= QRhi::EnableDebugMarkers;
    if (api == "null") {
        QRhiNullInitParams p;
        d.rhi.reset(QRhi::create(QRhi::Null, &p, flags));
#if QT_CONFIG(opengl)
    } else if (api == "opengl") {
        QRhiGles2InitParams p;
        d.glSurface.reset(QRhiGles2InitParams::newFallbackSurface());
        p.fallbackSurface = d.glSurface.get();
        d.rhi.reset(QRhi::create(QRhi::OpenGLES2, &p, flags));
#endif
#if QT_CONFIG(metal)
    } else if (api == "metal") {
        QRhiMetalInitParams p;
        d.rhi.reset(QRhi::create(QRhi::Metal, &p, flags));
#endif
#ifdef Q_OS_WIN
    } else if (api == "d3d11" || api == "d3d12") {
        if (api == "d3d12") {
            QRhiD3D12InitParams p;
            d.rhi.reset(QRhi::create(QRhi::D3D12, &p, flags));
        } else {
            QRhiD3D11InitParams p;
            d.rhi.reset(QRhi::create(QRhi::D3D11, &p, flags));
        }
#endif
#ifdef EQB_RHI_VULKAN
    } else if (api == "vulkan") {
        d.vulkan = std::make_unique<QVulkanInstance>();
        if (qEnvironmentVariableIsSet("EQB_GPU_DEBUG")) d.vulkan->setLayers({"VK_LAYER_KHRONOS_validation"});
        d.vulkan->setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
        d.vulkan->setApiVersion(d.vulkan->supportedApiVersion());  // unset reads as "below 1.0" to some layers
        if (d.vulkan->create()) {
            QRhiVulkanInitParams p;
            p.inst = d.vulkan.get();
            d.rhi.reset(QRhi::create(QRhi::Vulkan, &p, flags));
        }
#endif
    }
    if (!d.rhi) {
        gpu::markFailed(QObject::tr("the %1 graphics driver didn't start").arg(api));
        return nullptr;
    }
    // A driver that draws on the CPU itself (lavapipe/llvmpipe, SwiftShader, Windows' WARP - what a
    // VM or a machine without a working GPU driver gets) is several times slower than Cohort's own
    // CPU drawing: no use. EQB_GPU_SOFTWARE=1 allows it (tests).
    const QRhiDriverInfo info = d.rhi->driverInfo();
    const QString name = QString::fromUtf8(info.deviceName);
    const bool software = info.deviceType == QRhiDriverInfo::CpuDevice || name.contains("llvmpipe", Qt::CaseInsensitive) ||
                          name.contains("softpipe", Qt::CaseInsensitive) || name.contains("SwiftShader", Qt::CaseInsensitive) ||
                          name.contains("Basic Render Driver", Qt::CaseInsensitive);
    if (software && !qEnvironmentVariableIsSet("EQB_GPU_SOFTWARE")) {
        d.rhi.reset();
        gpu::markFailed(QObject::tr("the only graphics driver is a software one (%1), slower than Cohort's own drawing").arg(name));
        return nullptr;
    }
    d.vs = loadShader("lines.vert");
    d.fs = loadShader("lines.frag");
    if (!d.vs.isValid() || !d.fs.isValid()) {
        d.rhi.reset();
        gpu::markFailed(QObject::tr("its shaders are missing from this build"));
        return nullptr;
    }
    if (!d.idle) {
        d.idle = new QTimer(qApp);
        d.idle->setSingleShot(true);
        d.idle->setInterval(30000);
        QObject::connect(d.idle, &QTimer::timeout, [] {
            if (gpuDevice().canvases == 0) gpuDevice().release();
        });
        // Gone before the application (and the Vulkan instance, the GL surface) is.
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, [] { gpuDevice().release(); });
    }
    return d.rhi.get();
}

}  // namespace

// What a canvas holds on the GPU: its picture (multisampled, then resolved into a plain texture to
// read back), depth, pipelines, and the mesh. Remade when the size or sampling changes.
struct GpuCanvas::Res {
    QRhi* rhi = nullptr;  // the device they were made on
    QSize size;
    int samples = 0;
    QRhiTexture::Format format = QRhiTexture::RGBA8;
    std::unique_ptr<QRhiTexture> tex, msaa;
    std::unique_ptr<QRhiRenderBuffer> depth;
    std::unique_ptr<QRhiTextureRenderTarget> rt;
    std::unique_ptr<QRhiRenderPassDescriptor> rp;
    std::unique_ptr<QRhiBuffer> vbuf, ubuf;
    std::unique_ptr<QRhiShaderResourceBindings> srb;
    std::unique_ptr<QRhiGraphicsPipeline> fill, lines, over, flat;
    QRhiReadbackResult readback;

    void releaseTarget() {
        fill.reset(), lines.reset(), over.reset(), flat.reset();
        rt.reset(), rp.reset(), depth.reset(), msaa.reset(), tex.reset();
    }
    ~Res() {
        // Only while the device lives (a canvas outliving Cohort's shutdown has nothing left to free).
        if (gpuDevice().rhi.get() != rhi) {
            (void)fill.release(), (void)lines.release(), (void)over.release(), (void)flat.release(), (void)rt.release(), (void)rp.release();
            (void)depth.release(), (void)msaa.release(), (void)tex.release(), (void)vbuf.release(), (void)ubuf.release();
            (void)srb.release();
        }
    }
};

GpuCanvas::GpuCanvas() {
    Device& d = gpuDevice();
    ++d.canvases;
    if (qEnvironmentVariableIsSet("EQB_GPU_DEBUG")) qInfo("gpu: canvas made (%d alive)", d.canvases);
    if (d.idle) d.idle->stop();
}

GpuCanvas::~GpuCanvas() {
    r_.reset();  // before the device can go
    Device& d = gpuDevice();
    if (--d.canvases == 0 && d.idle) d.idle->start();
    if (qEnvironmentVariableIsSet("EQB_GPU_DEBUG")) qInfo("gpu: canvas gone (%d alive)", d.canvases);
}

void GpuCanvas::setMesh(std::vector<Vertex> verts, std::vector<Draw> draws) {
    verts_ = std::move(verts);
    draws_ = std::move(draws);
    meshDirty_ = true;
}

QString GpuCanvas::device() {
    QRhi* r = gpuDevice().rhi.get();
    if (!r) return QStringLiteral("none");
    return QStringLiteral("%1 %2").arg(QLatin1String(r->backendName()), QString::fromUtf8(r->driverInfo().deviceName));
}

QImage GpuCanvas::render(QSize px, int samples, const Frame& f) {
    QRhi* rhi = eqb::ui::rhi();
    if (!rhi || px.isEmpty()) return {};
    if (r_ && r_->rhi != rhi) r_.reset();
    if (!r_) {
        r_ = std::make_unique<Res>();
        r_->rhi = rhi;
        // BGRA reads back as Qt's own pixel layout (ARGB32), so painting it needs no conversion. Not
        // on OpenGL: some drivers take a BGRA texture and hand it back in RGBA order, unsaid.
        r_->format = rhi->backend() != QRhi::OpenGLES2 && rhi->isTextureFormatSupported(QRhiTexture::BGRA8) ? QRhiTexture::BGRA8
                                                                                                           : QRhiTexture::RGBA8;
        r_->ubuf.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(Uniforms)));
        r_->ubuf->create();
        r_->srb.reset(rhi->newShaderResourceBindings());
        r_->srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(
            0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage, r_->ubuf.get())});
        r_->srb->create();
        meshDirty_ = true;
    }
    Res& r = *r_;
    // The nearest sample count the card offers (1 if it offers none above).
    int want = 1;
    for (int s : rhi->supportedSampleCounts())
        if (s <= samples) want = std::max(want, s);
    if (want > 1 && !rhi->isFeatureSupported(QRhi::MultisampleTexture)) want = 1;

    if (!r.rt || r.size != px || r.samples != want) {
        r.releaseTarget();
        r.size = px, r.samples = want;
        r.tex.reset(rhi->newTexture(r.format, px, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        bool ok = r.tex->create();
        if (want > 1) {
            r.msaa.reset(rhi->newTexture(r.format, px, want, QRhiTexture::RenderTarget));
            ok = ok && r.msaa->create();
        }
        r.depth.reset(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, px, want));
        ok = ok && r.depth->create();
        QRhiColorAttachment colour(want > 1 ? r.msaa.get() : r.tex.get());
        if (want > 1) colour.setResolveTexture(r.tex.get());
        QRhiTextureRenderTargetDescription desc(colour);
        desc.setDepthStencilBuffer(r.depth.get());
        r.rt.reset(rhi->newTextureRenderTarget(desc));
        r.rp.reset(r.rt->newCompatibleRenderPassDescriptor());
        r.rt->setRenderPassDescriptor(r.rp.get());
        ok = ok && r.rt->create();
        auto make = [&](QRhiGraphicsPipeline::Topology topo, bool depthTest, bool depthWrite, int bias) {
            std::unique_ptr<QRhiGraphicsPipeline> p(rhi->newGraphicsPipeline());
            p->setShaderStages({{QRhiShaderStage::Vertex, gpuDevice().vs}, {QRhiShaderStage::Fragment, gpuDevice().fs}});
            QRhiVertexInputLayout layout;
            layout.setBindings({QRhiVertexInputBinding(sizeof(Vertex))});
            layout.setAttributes({QRhiVertexInputAttribute(0, 0, QRhiVertexInputAttribute::Float3, 0),
                                  QRhiVertexInputAttribute(0, 1, QRhiVertexInputAttribute::Float4, 3 * sizeof(float)),
                                  QRhiVertexInputAttribute(0, 2, QRhiVertexInputAttribute::Float, 7 * sizeof(float))});
            p->setVertexInputLayout(layout);
            p->setShaderResourceBindings(r.srb.get());
            p->setRenderPassDescriptor(r.rp.get());
            p->setSampleCount(want);
            p->setTopology(topo);
            p->setDepthTest(depthTest);
            p->setDepthWrite(depthWrite);
            p->setDepthOp(QRhiGraphicsPipeline::LessOrEqual);
            QRhiGraphicsPipeline::TargetBlend blend;  // premultiplied "over": opaque colours just replace
            blend.enable = true;
            blend.srcColor = blend.srcAlpha = QRhiGraphicsPipeline::One;
            blend.dstColor = blend.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
            p->setTargetBlends({blend});
            if (bias) {
                p->setDepthBias(bias);
                p->setSlopeScaledDepthBias(1.0f);
            }
            if (!p->create()) ok = false;
            return p;
        };
        r.fill = make(QRhiGraphicsPipeline::Triangles, true, true, 2);
        r.lines = make(QRhiGraphicsPipeline::Lines, true, false, 0);
        r.over = make(QRhiGraphicsPipeline::Lines, false, false, 0);
        r.flat = make(QRhiGraphicsPipeline::Triangles, false, false, 0);
        if (!ok) {
            r_.reset();
            gpu::markFailed(QObject::tr("the GPU couldn't set up a %1x%2 picture").arg(px.width()).arg(px.height()));
            return {};
        }
    }

    QRhiCommandBuffer* cb = nullptr;
    if (rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess) {
        r_.reset();
        gpu::markFailed(QObject::tr("the GPU stopped drawing"));
        return {};
    }
    QRhiResourceUpdateBatch* u = rhi->nextResourceUpdateBatch();
    if (meshDirty_ && !verts_.empty()) {
        const auto bytes = static_cast<quint32>(verts_.size() * sizeof(Vertex));
        if (!r.vbuf || r.vbuf->size() < bytes) {
            r.vbuf.reset(rhi->newBuffer(QRhiBuffer::Static, QRhiBuffer::VertexBuffer, bytes));
            r.vbuf->create();
        }
        u->uploadStaticBuffer(r.vbuf.get(), 0, bytes, verts_.data());
    }
    meshDirty_ = false;
    Uniforms un{};
    const QMatrix4x4 mvp = rhi->clipSpaceCorrMatrix() * f.viewProj;
    std::memcpy(un.viewProj, mvp.constData(), sizeof un.viewProj);
    un.camPos[0] = f.camPos.x(), un.camPos[1] = f.camPos.y(), un.camPos[2] = f.camPos.z();
    un.camFwd[0] = f.camFwd.x(), un.camFwd[1] = f.camFwd.y(), un.camFwd[2] = f.camFwd.z();
    un.bg[0] = static_cast<float>(f.bg.redF()), un.bg[1] = static_cast<float>(f.bg.greenF()), un.bg[2] = static_cast<float>(f.bg.blueF());
    un.bg[3] = 1;
    un.params[0] = f.fog;
    un.params[1] = static_cast<float>(std::max(1, f.buckets));
    un.params[2] = f.clampFar ? 1.0f : 0.0f;
    u->updateDynamicBuffer(r.ubuf.get(), 0, sizeof un, &un);

    cb->beginPass(r.rt.get(), f.bg, {1.0f, 0}, u);
    if (r.vbuf && !draws_.empty()) {
        const QRhiCommandBuffer::VertexInput input(r.vbuf.get(), 0);
        QRhiGraphicsPipeline* bound = nullptr;
        for (const Draw& d : draws_) {
            if (d.count == 0) continue;
            QRhiGraphicsPipeline* p = d.pass == Pass::Fill    ? r.fill.get()
                                      : d.pass == Pass::Lines ? r.lines.get()
                                      : d.pass == Pass::Flat  ? r.flat.get()
                                                              : r.over.get();
            if (p != bound) {
                cb->setGraphicsPipeline(p);
                // After the pipeline: Vulkan and Metal take the viewport as part of its state.
                cb->setViewport({0, 0, static_cast<float>(px.width()), static_cast<float>(px.height())});
                cb->setShaderResources(r.srb.get());
                cb->setVertexInput(0, 1, &input);
                bound = p;
            }
            cb->draw(d.count, 1, d.first, 0);
        }
    }
    QRhiResourceUpdateBatch* back = rhi->nextResourceUpdateBatch();
    back->readBackTexture(QRhiReadbackDescription(r.tex.get()), &r.readback);
    cb->endPass(back);
    rhi->endOffscreenFrame();  // waits for the GPU: the picture is read back when this returns

    const QByteArray& data = r.readback.data;
    const qsizetype stride = static_cast<qsizetype>(px.width()) * 4;
    if (data.size() < stride * px.height()) {
        gpu::markFailed(QObject::tr("the GPU's picture couldn't be read back"));
        return {};
    }
    const QImage::Format fmt = r.format == QRhiTexture::BGRA8 ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGBA8888_Premultiplied;
    QImage img(reinterpret_cast<const uchar*>(data.constData()), px.width(), px.height(), stride, fmt);
    if (rhi->isYUpInFramebuffer()) {  // OpenGL: bottom row first
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        return img.flipped(Qt::Vertical);
#else
        return img.mirrored(false, true);
#endif
    }
    return img.copy();  // its own pixels: the next render reuses the readback buffer
}

int gpu::selfTest(const QString& outFile) {
    QStringList report;
    report << QStringLiteral("api: %1").arg(apiName());
    int bad = 0;
    {
        // 64x48: a red line across the top, a green triangle filling the bottom-left half of the
        // bottom, everything else the dark background. Flat colours (one band, no fog).
        GpuCanvas c;
        std::vector<GpuCanvas::Vertex> v = {
            {2, 4.5f, 0, 1, 0, 0, 0}, {62, 4.5f, 0, 1, 0, 0, 0},                             // line, row 4
            {0, 24, 0, 0, 1, 0, 0},  {64, 48, 0, 0, 1, 0, 0}, {0, 48, 0, 0, 1, 0, 0},         // triangle
            {2, 14.5f, 0, 0.5f, 0.5f, 0.5f, 0}, {62, 14.5f, 0, 0.5f, 0.5f, 0.5f, 0},           // grey line, row 14
        };
        c.setMesh(v, {{GpuCanvas::Pass::LinesOver, 0, 2}, {GpuCanvas::Pass::Fill, 2, 3}, {GpuCanvas::Pass::LinesOver, 5, 2}});
        GpuCanvas::Frame f;
        f.viewProj.ortho(0, 64, 48, 0, -1, 1);  // widget-style: y down
        f.bg = QColor(10, 20, 30);
        for (int samples : {1, 4}) {
            const QImage img = c.render(QSize(64, 48), samples, f);
            if (img.isNull()) {
                report << QStringLiteral("render (%1x): FAILED - %2").arg(samples).arg(failure());
                ++bad;
                break;
            }
            auto near = [&](int x, int y, QColor want) {
                const QColor got = img.pixelColor(x, y);
                const bool ok = std::abs(got.red() - want.red()) < 40 && std::abs(got.green() - want.green()) < 40 &&
                                std::abs(got.blue() - want.blue()) < 40;
                if (!ok) {
                    report << QStringLiteral("  (%1x) pixel %2,%3: got %4, wanted %5").arg(samples).arg(x).arg(y).arg(got.name(), want.name());
                    ++bad;
                }
            };
            near(32, 4, Qt::red);                  // the line, at the top: not upside down
            near(4, 44, Qt::green);                // inside the triangle
            near(60, 30, QColor(10, 20, 30));      // outside it: the background
            near(32, 40, Qt::green);               // the triangle's middle
            near(32, 14, QColor(128, 128, 128));   // the grey line: colours come through as given
            report << QStringLiteral("render (%1x): %2").arg(samples).arg(bad ? QStringLiteral("wrong pixels") : QStringLiteral("ok"));
        }
        report << QStringLiteral("device: %1").arg(GpuCanvas::device());
    }
    if (!failure().isEmpty()) report << QStringLiteral("failure: %1").arg(failure());
    gpuDevice().release();  // now, while the application is still here
    report.prepend(bad == 0 && failure().isEmpty() ? QStringLiteral("OK") : QStringLiteral("FAIL"));
    QFile f(outFile);
    if (f.open(QIODevice::WriteOnly | QIODevice::Text)) f.write(report.join('\n').toUtf8() + '\n');
    return bad == 0 && failure().isEmpty() ? 0 : 1;
}

}  // namespace eqb::ui
