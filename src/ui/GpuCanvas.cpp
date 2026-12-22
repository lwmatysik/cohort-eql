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

#include <cstddef>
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

// The uniform block, std140: mat4, then five vec4s.
struct Uniforms {
    float viewProj[16];
    float camPos[4];
    float camFwd[4];
    float bg[4];
    float params[4];    // fog, buckets, clamp past the fog, smooth lines' shortest
    float viewport[4];  // device pixels: width, height, default line width
};
static_assert(sizeof(Uniforms) == 144);

// The glow passes' block: a step or strength, the flip; the ground, premultiplied.
struct PostUniforms {
    float p[4];
    float bg[4];
};
static_assert(sizeof(PostUniforms) == 32);

// A smooth line, one instance: its ends, colour (and extra depth bands), opacity and width.
struct Wide {
    float a[3], b[3], rgb[3], dim, alpha, width;
};
static_assert(sizeof(Wide) == 48);
// The six corners each smooth line's strip is made of: side, which end.
constexpr float kCorners[12] = {-1, 0, 1, 0, 1, 1, -1, 0, 1, 1, -1, 1};
// One triangle over the whole picture, for the glow's passes.
constexpr float kScreenTri[6] = {-1, -1, 3, -1, -1, 3};

bool isLinePass(GpuCanvas::Pass p) {
    return p == GpuCanvas::Pass::Lines || p == GpuCanvas::Pass::LinesOver || p == GpuCanvas::Pass::LinesOnce;
}

bool usesDepth(GpuCanvas::Pass p) {
    return p == GpuCanvas::Pass::Fill || p == GpuCanvas::Pass::Lines || p == GpuCanvas::Pass::LinesOnce;
}

// One GPU device for every canvas, made the first time one draws. Its resources are released
// before it goes (the canvases' own, via their destructors; whatever's left when Cohort quits).
struct Device {
#ifdef EQB_RHI_VULKAN
    std::unique_ptr<QVulkanInstance> vulkan;
#endif
    std::unique_ptr<QOffscreenSurface> glSurface;
    std::unique_ptr<QRhi> rhi;
    QShader vs, fs, wideVs, wideFs, postVs, blurFs, glowFs;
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
    d.wideVs = loadShader("wide.vert");
    d.wideFs = loadShader("wide.frag");
    d.postVs = loadShader("post.vert");
    d.blurFs = loadShader("blur.frag");
    d.glowFs = loadShader("glow.frag");
    if (!d.vs.isValid() || !d.fs.isValid() || !d.wideVs.isValid() || !d.wideFs.isValid() || !d.postVs.isValid() ||
        !d.blurFs.isValid() || !d.glowFs.isValid()) {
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
    static constexpr int kPasses = 5;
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
    // By pass, and by whether it draws smooth lines (instances); made the first time each is used.
    std::unique_ptr<QRhiGraphicsPipeline> pipes[kPasses][2];
    // Smooth lines: the corners, and the lines (instances).
    std::unique_ptr<QRhiBuffer> corners, wbuf;
    // The glow: the picture blurred one way into a, the other into b (half size), then added over
    // the picture into out, which is what's read back.
    std::unique_ptr<QRhiTexture> glowA, glowB, out;
    std::unique_ptr<QRhiTextureRenderTarget> rtA, rtB, rtOut;
    std::unique_ptr<QRhiRenderPassDescriptor> rpA, rpB, rpOut;
    std::unique_ptr<QRhiSampler> sampler;
    std::unique_ptr<QRhiBuffer> screenTri, uH, uV, uOut;
    std::unique_ptr<QRhiShaderResourceBindings> srbH, srbV, srbOut;
    std::unique_ptr<QRhiGraphicsPipeline> blur, composite;
    QRhiReadbackResult readback;

    void releaseGlow() {
        blur.reset(), composite.reset(), srbH.reset(), srbV.reset(), srbOut.reset();
        rtA.reset(), rtB.reset(), rtOut.reset(), rpA.reset(), rpB.reset(), rpOut.reset();
        glowA.reset(), glowB.reset(), out.reset();
    }
    // The pictures. The pipelines and the pass they're made for only depend on the sampling and on
    // having a depth buffer, so a new size (a window being resized) keeps them.
    void releaseTarget(bool pipelinesToo) {
        releaseGlow();
        rt.reset(), depth.reset(), msaa.reset(), tex.reset();
        if (!pipelinesToo) return;
        for (auto& p : pipes) p[0].reset(), p[1].reset();
        rp.reset();
    }
    ~Res() {
        // Only while the device lives (a canvas outliving Cohort's shutdown has nothing left to free).
        if (gpuDevice().rhi.get() != rhi) {
            auto forget = [](auto&... ptrs) { ((void)ptrs.release(), ...); };
            for (auto& p : pipes) forget(p[0], p[1]);
            forget(blur, composite);
            forget(rt, rtA, rtB, rtOut, rp, rpA, rpB, rpOut, depth, msaa, tex, glowA, glowB, out, sampler);
            forget(vbuf, ubuf, corners, wbuf, screenTri, uH, uV, uOut, srb, srbH, srbV, srbOut);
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
    meshSet_ = meshDirty_ = true;
}

bool GpuCanvas::needsMesh(bool smoothLines) const {
    if (!meshSet_) return true;
    if (meshDirty_) return false;  // still here, to upload either way
    QRhi* r = eqb::ui::rhi();
    return !r || !r_ || r_->rhi != r || meshSmooth_ != (smoothLines && r->isFeatureSupported(QRhi::Instancing));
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
    }
    Res& r = *r_;
    // Smooth lines, unless the card can't draw instanced: then its own lines.
    const bool smooth = f.smoothLines && rhi->isFeatureSupported(QRhi::Instancing);
    bool fills = false, deep = r.depth != nullptr;  // (a depth buffer once needed stays: no back and forth)
    for (const Draw& d : draws_) fills |= d.pass == Pass::Fill, deep |= usesDepth(d.pass);
    // Smooth lines fade their own edges, so multisampling is only for the 3D view's walls and
    // floors. (Flat areas are the ones under a chart's line, which covers their edge.)
    if (smooth && !fills) samples = 1;
    // The nearest sample count the card offers (1 if it offers none above).
    int want = 1;
    for (int s : rhi->supportedSampleCounts())
        if (s <= samples) want = std::max(want, s);
    if (want > 1 && !rhi->isFeatureSupported(QRhi::MultisampleTexture)) want = 1;

    bool ok = true;
    if (!r.rt || r.size != px || r.samples != want || deep != (r.depth != nullptr)) {
        r.releaseTarget(r.samples != want || deep != (r.depth != nullptr));
        r.size = px, r.samples = want;
        r.tex.reset(rhi->newTexture(r.format, px, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        ok = r.tex->create();
        if (want > 1) {
            r.msaa.reset(rhi->newTexture(r.format, px, want, QRhiTexture::RenderTarget));
            ok = ok && r.msaa->create();
        }
        if (deep) {
            r.depth.reset(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, px, want));
            ok = ok && r.depth->create();
        }
        QRhiColorAttachment colour(want > 1 ? r.msaa.get() : r.tex.get());
        if (want > 1) colour.setResolveTexture(r.tex.get());
        QRhiTextureRenderTargetDescription desc(colour);
        if (deep) desc.setDepthStencilBuffer(r.depth.get());
        r.rt.reset(rhi->newTextureRenderTarget(desc));
        if (!r.rp) r.rp.reset(r.rt->newCompatibleRenderPassDescriptor());
        r.rt->setRenderPassDescriptor(r.rp.get());
        ok = ok && r.rt->create();
    }
    // A pass's pipeline, for the card's own primitives or for smooth lines (instances).
    auto pipeline = [&](Pass pass, bool wide) {
        auto& p = r.pipes[static_cast<int>(pass)][wide ? 1 : 0];
        if (p) return p.get();
        p.reset(rhi->newGraphicsPipeline());
        QRhiVertexInputLayout layout;
        if (wide) {
            // Six corners per line from one buffer, the line itself per instance.
            p->setShaderStages({{QRhiShaderStage::Vertex, gpuDevice().wideVs}, {QRhiShaderStage::Fragment, gpuDevice().wideFs}});
            layout.setBindings({QRhiVertexInputBinding(2 * sizeof(float)),
                                QRhiVertexInputBinding(sizeof(Wide), QRhiVertexInputBinding::PerInstance)});
            layout.setAttributes({QRhiVertexInputAttribute(0, 0, QRhiVertexInputAttribute::Float2, 0),
                                  QRhiVertexInputAttribute(1, 1, QRhiVertexInputAttribute::Float3, offsetof(Wide, a)),
                                  QRhiVertexInputAttribute(1, 2, QRhiVertexInputAttribute::Float3, offsetof(Wide, b)),
                                  QRhiVertexInputAttribute(1, 3, QRhiVertexInputAttribute::Float4, offsetof(Wide, rgb)),
                                  QRhiVertexInputAttribute(1, 4, QRhiVertexInputAttribute::Float2, offsetof(Wide, alpha))});
        } else {
            p->setShaderStages({{QRhiShaderStage::Vertex, gpuDevice().vs}, {QRhiShaderStage::Fragment, gpuDevice().fs}});
            layout.setBindings({QRhiVertexInputBinding(sizeof(Vertex))});
            layout.setAttributes({QRhiVertexInputAttribute(0, 0, QRhiVertexInputAttribute::Float3, 0),
                                  QRhiVertexInputAttribute(0, 1, QRhiVertexInputAttribute::Float4, 3 * sizeof(float)),
                                  QRhiVertexInputAttribute(0, 2, QRhiVertexInputAttribute::Float, 7 * sizeof(float))});
        }
        p->setVertexInputLayout(layout);
        p->setShaderResourceBindings(r.srb.get());
        p->setRenderPassDescriptor(r.rp.get());
        p->setSampleCount(r.samples);
        p->setTopology(!wide && isLinePass(pass) ? QRhiGraphicsPipeline::Lines : QRhiGraphicsPipeline::Triangles);
        // Smooth see-through lines cover a pixel once: nearer polylines only, and each marks its depth.
        const bool once = wide && pass == Pass::LinesOnce;
        p->setDepthTest(pass == Pass::Fill || pass == Pass::Lines || once);
        p->setDepthWrite(pass == Pass::Fill || once);
        p->setDepthOp(once ? QRhiGraphicsPipeline::Less : QRhiGraphicsPipeline::LessOrEqual);
        QRhiGraphicsPipeline::TargetBlend blend;  // premultiplied "over": opaque colours just replace
        blend.enable = true;
        blend.srcColor = blend.srcAlpha = QRhiGraphicsPipeline::One;
        blend.dstColor = blend.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
        p->setTargetBlends({blend});
        if (pass == Pass::Fill) {  // a touch back, so lines on a wall show
            p->setDepthBias(2);
            p->setSlopeScaledDepthBias(1.0f);
        }
        if (!p->create()) ok = false;
        return p.get();
    };
    for (const Draw& d : draws_)  // before the frame begins, so a failure can still back out
        if (d.count > 0) pipeline(d.pass, smooth && isLinePass(d.pass));
    if (!ok) {
        r_.reset();
        gpu::markFailed(QObject::tr("the GPU couldn't set up a %1x%2 picture").arg(px.width()).arg(px.height()));
        return {};
    }

    // The glow's targets, half size, and the picture it's added to: made when it's first wanted.
    const bool glow = f.glow > 0;
    if (!glow && r.out) r.releaseGlow();
    const bool newGlow = glow && !r.out;
    if (newGlow) {
        const QSize half((px.width() + 1) / 2, (px.height() + 1) / 2);
        auto target = [&](QSize size, std::unique_ptr<QRhiTexture>& tex, std::unique_ptr<QRhiTextureRenderTarget>& rt,
                          std::unique_ptr<QRhiRenderPassDescriptor>& rp, QRhiTexture::Flags extra) {
            tex.reset(rhi->newTexture(r.format, size, 1, QRhiTexture::RenderTarget | extra));
            ok = ok && tex->create();
            rt.reset(rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(tex.get()))));
            rp.reset(rt->newCompatibleRenderPassDescriptor());
            rt->setRenderPassDescriptor(rp.get());
            ok = ok && rt->create();
        };
        target(half, r.glowA, r.rtA, r.rpA, {});
        target(half, r.glowB, r.rtB, r.rpB, {});
        target(px, r.out, r.rtOut, r.rpOut, QRhiTexture::UsedAsTransferSource);
        if (!r.sampler) {
            r.sampler.reset(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None, QRhiSampler::ClampToEdge,
                                            QRhiSampler::ClampToEdge));
            ok = ok && r.sampler->create();
            r.screenTri.reset(rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, sizeof kScreenTri));
            ok = ok && r.screenTri->create();
            for (auto* u : {&r.uH, &r.uV, &r.uOut}) {
                u->reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(PostUniforms)));
                ok = ok && (*u)->create();
            }
        }
        const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
        auto bindings = [&](QRhiBuffer* u, QRhiTexture* a, QRhiTexture* b) {
            std::unique_ptr<QRhiShaderResourceBindings> srb(rhi->newShaderResourceBindings());
            QList<QRhiShaderResourceBinding> list{QRhiShaderResourceBinding::uniformBuffer(0, stages, u),
                                                  QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, a, r.sampler.get())};
            if (b) list << QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, b, r.sampler.get());
            srb->setBindings(list.cbegin(), list.cend());
            ok = ok && srb->create();
            return srb;
        };
        r.srbH = bindings(r.uH.get(), r.tex.get(), nullptr);
        r.srbV = bindings(r.uV.get(), r.glowA.get(), nullptr);
        r.srbOut = bindings(r.uOut.get(), r.tex.get(), r.glowB.get());
        auto post = [&](const QShader& fs, QRhiShaderResourceBindings* srb, QRhiRenderPassDescriptor* rp) {
            std::unique_ptr<QRhiGraphicsPipeline> p(rhi->newGraphicsPipeline());
            p->setShaderStages({{QRhiShaderStage::Vertex, gpuDevice().postVs}, {QRhiShaderStage::Fragment, fs}});
            QRhiVertexInputLayout layout;
            layout.setBindings({QRhiVertexInputBinding(2 * sizeof(float))});
            layout.setAttributes({QRhiVertexInputAttribute(0, 0, QRhiVertexInputAttribute::Float2, 0)});
            p->setVertexInputLayout(layout);
            p->setShaderResourceBindings(srb);
            p->setRenderPassDescriptor(rp);
            ok = ok && p->create();
            return p;
        };
        r.blur = post(gpuDevice().blurFs, r.srbH.get(), r.rpA.get());
        r.composite = post(gpuDevice().glowFs, r.srbOut.get(), r.rpOut.get());
        if (!ok) {
            r_.reset();
            gpu::markFailed(QObject::tr("the GPU couldn't set up the glow"));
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
    if (newGlow) u->uploadStaticBuffer(r.screenTri.get(), kScreenTri);
    if (meshDirty_) {
        // Smooth lines go as one instance a line; everything else (and the card's own lines) as
        // vertices. Only what's drawn goes to the GPU, and nothing's kept here afterwards.
        std::vector<Wide> wide;
        std::vector<Vertex> kept;
        at_.assign(draws_.size(), {0, 0});
        bool anyWide = false;
        for (const Draw& d : draws_) anyWide |= smooth && isLinePass(d.pass);
        for (size_t i = 0; i < draws_.size(); ++i) {
            const Draw& d = draws_[i];
            const size_t from = std::min<size_t>(d.first, verts_.size()), to = std::min<size_t>(from + d.count, verts_.size());
            if (!anyWide) {
                at_[i] = {static_cast<quint32>(from), static_cast<quint32>(to - from)};
            } else if (!isLinePass(d.pass)) {
                at_[i] = {static_cast<quint32>(kept.size()), static_cast<quint32>(to - from)};
                kept.insert(kept.end(), verts_.begin() + static_cast<std::ptrdiff_t>(from), verts_.begin() + static_cast<std::ptrdiff_t>(to));
            } else {
                const size_t first = wide.size();
                wide.reserve(first + (to - from) / 2);
                for (size_t k = from; k + 1 < to; k += 2) {
                    const Vertex& a = verts_[k];
                    const Vertex& b = verts_[k + 1];
                    wide.push_back({{a.x, a.y, a.z}, {b.x, b.y, b.z}, {a.r, a.g, a.b}, a.dim, a.a, a.w});
                }
                at_[i] = {static_cast<quint32>(first), static_cast<quint32>(wide.size() - first)};
            }
        }
        if (anyWide) verts_ = std::move(kept);
        auto upload = [&](std::unique_ptr<QRhiBuffer>& buf, const void* data, size_t size) {
            if (size == 0) return buf.reset();
            const auto bytes = static_cast<quint32>(size);
            // A buffer that fits is reused, unless it's grown far too big for what's in it.
            if (!buf || buf->size() < bytes || buf->size() / 4 > std::max<quint32>(bytes, 64 * 1024)) {
                buf.reset(rhi->newBuffer(QRhiBuffer::Static, QRhiBuffer::VertexBuffer, bytes));
                buf->create();
            }
            u->uploadStaticBuffer(buf.get(), 0, bytes, data);
        };
        upload(r.vbuf, verts_.data(), verts_.size() * sizeof(Vertex));
        upload(r.wbuf, wide.data(), wide.size() * sizeof(Wide));
        if (anyWide && !r.corners) {
            r.corners.reset(rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, sizeof kCorners));
            r.corners->create();
            u->uploadStaticBuffer(r.corners.get(), kCorners);
        }
        verts_ = {};
        meshDirty_ = false;
        meshSmooth_ = smooth;
    }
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
    un.params[3] = f.minLength;
    un.viewport[0] = static_cast<float>(px.width()), un.viewport[1] = static_cast<float>(px.height());
    un.viewport[2] = f.lineWidth;
    u->updateDynamicBuffer(r.ubuf.get(), 0, sizeof un, &un);
    if (glow) {
        // The backend's textures run the other way up from its clip space (Direct3D, Metal).
        const float flip = rhi->isYUpInNDC() != rhi->isYUpInFramebuffer() ? 1.0f : 0.0f;
        const float a = static_cast<float>(f.bg.alphaF());
        const PostUniforms h{{1.0f / static_cast<float>(r.glowA->pixelSize().width()), 0, 0, flip}, {}};
        const PostUniforms v{{0, 1.0f / static_cast<float>(r.glowA->pixelSize().height()), 0, flip}, {}};
        const PostUniforms o{{f.glow, 0, 0, flip},
                             {static_cast<float>(f.bg.redF()) * a, static_cast<float>(f.bg.greenF()) * a, static_cast<float>(f.bg.blueF()) * a, a}};
        u->updateDynamicBuffer(r.uH.get(), 0, sizeof h, &h);
        u->updateDynamicBuffer(r.uV.get(), 0, sizeof v, &v);
        u->updateDynamicBuffer(r.uOut.get(), 0, sizeof o, &o);
    }

    cb->beginPass(r.rt.get(), f.bg, {1.0f, 0}, u);
    const QRhiViewport viewport(0, 0, static_cast<float>(px.width()), static_cast<float>(px.height()));
    if (!draws_.empty()) {
        QRhiGraphicsPipeline* bound = nullptr;
        for (size_t i = 0; i < draws_.size() && i < at_.size(); ++i) {
            const auto [first, count] = at_[i];
            const bool wide = smooth && isLinePass(draws_[i].pass);
            if (count == 0 || !(wide ? r.wbuf : r.vbuf)) continue;
            QRhiGraphicsPipeline* p = pipeline(draws_[i].pass, wide);
            if (p != bound) {
                cb->setGraphicsPipeline(p);
                // After the pipeline: Vulkan and Metal take the viewport as part of its state.
                cb->setViewport(viewport);
                cb->setShaderResources(r.srb.get());
                bound = p;
                if (!wide) {
                    const QRhiCommandBuffer::VertexInput input(r.vbuf.get(), 0);
                    cb->setVertexInput(0, 1, &input);
                }
            }
            if (wide) {
                const QRhiCommandBuffer::VertexInput in[] = {{r.corners.get(), 0}, {r.wbuf.get(), first * static_cast<quint32>(sizeof(Wide))}};
                cb->setVertexInput(0, 2, in);
                cb->draw(6, count, 0, 0);
            } else {
                cb->draw(count, 1, first, 0);
            }
        }
    }
    QRhiResourceUpdateBatch* back = rhi->nextResourceUpdateBatch();
    if (!glow) {
        back->readBackTexture(QRhiReadbackDescription(r.tex.get()), &r.readback);
        cb->endPass(back);
    } else {
        cb->endPass();
        const QRhiCommandBuffer::VertexInput tri(r.screenTri.get(), 0);
        auto pass = [&](QRhiTextureRenderTarget* rt, QRhiGraphicsPipeline* p, QRhiShaderResourceBindings* srb, QSize size,
                        QRhiResourceUpdateBatch* after) {
            cb->beginPass(rt, QColor(0, 0, 0, 0), {1.0f, 0});
            cb->setGraphicsPipeline(p);
            cb->setViewport({0, 0, static_cast<float>(size.width()), static_cast<float>(size.height())});
            cb->setShaderResources(srb);
            cb->setVertexInput(0, 1, &tri);
            cb->draw(3);
            cb->endPass(after);
        };
        const QSize half = r.glowA->pixelSize();
        pass(r.rtA.get(), r.blur.get(), r.srbH.get(), half, nullptr);  // across
        pass(r.rtB.get(), r.blur.get(), r.srbV.get(), half, nullptr);  // down
        back->readBackTexture(QRhiReadbackDescription(r.out.get()), &r.readback);
        pass(r.rtOut.get(), r.composite.get(), r.srbOut.get(), px, back);  // over the picture
    }
    rhi->endOffscreenFrame();  // waits for the GPU: the picture is read back when this returns

    QByteArray data = std::exchange(r.readback.data, {});
    const qsizetype stride = static_cast<qsizetype>(px.width()) * 4;
    if (data.size() < stride * px.height()) {
        gpu::markFailed(QObject::tr("the GPU's picture couldn't be read back"));
        return {};
    }
    // On an opaque background every pixel is: said so, painting it is a plain copy, not a blend.
    const bool opaque = f.bg.alpha() == 255, bgra = r.format == QRhiTexture::BGRA8;
    const QImage::Format fmt = opaque ? (bgra ? QImage::Format_RGB32 : QImage::Format_RGBX8888)
                                      : (bgra ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGBA8888_Premultiplied);
    if (rhi->isYUpInFramebuffer()) {  // OpenGL: bottom row first
        const QImage img(reinterpret_cast<const uchar*>(data.constData()), px.width(), px.height(), stride, fmt);
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        return img.flipped(Qt::Vertical);
#else
        return img.mirrored(false, true);
#endif
    }
    // The picture takes the read-back bytes over as they are: no copy of a whole screen a frame.
    auto* held = new QByteArray(std::move(data));
    return QImage(reinterpret_cast<uchar*>(held->data()), px.width(), px.height(), stride, fmt,
                  [](void* b) { delete static_cast<QByteArray*>(b); }, held);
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
        const std::vector<GpuCanvas::Draw> draws = {{GpuCanvas::Pass::LinesOver, 0, 2}, {GpuCanvas::Pass::Fill, 2, 3}, {GpuCanvas::Pass::LinesOver, 5, 2}};
        GpuCanvas::Frame f;
        f.viewProj.ortho(0, 64, 48, 0, -1, 1);  // widget-style: y down
        f.bg = QColor(10, 20, 30);
        // Plain at 1x and 4x; smooth lines; smooth lines with the glow.
        struct Way { int samples; bool smooth; float glow; const char* name; };
        for (const Way& w : {Way{1, false, 0, "1x"}, Way{4, false, 0, "4x"}, Way{4, true, 0, "smooth lines"}, Way{4, true, 1, "glow"}}) {
            const int samples = w.samples;
            f.smoothLines = w.smooth;
            f.glow = w.glow;
            const int before = bad;
            if (c.needsMesh(f.smoothLines)) c.setMesh(v, draws);
            const QImage img = c.render(QSize(64, 48), samples, f);
            if (img.isNull()) {
                report << QStringLiteral("render (%1): FAILED - %2").arg(QLatin1String(w.name), failure());
                ++bad;
                break;
            }
            auto near = [&](int x, int y, QColor want) {
                const QColor got = img.pixelColor(x, y);
                const bool ok = std::abs(got.red() - want.red()) < 40 && std::abs(got.green() - want.green()) < 40 &&
                                std::abs(got.blue() - want.blue()) < 40;
                if (!ok) {
                    report << QStringLiteral("  (%1) pixel %2,%3: got %4, wanted %5").arg(QLatin1String(w.name)).arg(x).arg(y).arg(got.name(), want.name());
                    ++bad;
                }
            };
            near(32, 4, Qt::red);                  // the line, at the top: not upside down
            near(4, 44, Qt::green);                // inside the triangle
            near(32, 40, Qt::green);               // the triangle's middle
            near(32, 14, QColor(128, 128, 128));   // the grey line: colours come through as given
            if (w.glow == 0) {
                near(60, 30, QColor(10, 20, 30));  // outside it: the background
                near(32, 7, QColor(10, 20, 30));   // beside the red line: nothing
            } else {
                // The glow: beside the red line, redder than the ground; far from everything, none.
                const QColor beside = img.pixelColor(32, 7);
                if (beside.red() < 10 + 12) {
                    report << QStringLiteral("  (glow) pixel 32,7: got %1, wanted a red glow").arg(beside.name());
                    ++bad;
                }
                near(60, 26, QColor(10, 20, 30));
            }
            report << QStringLiteral("render (%1): %2").arg(QLatin1String(w.name), bad > before ? QStringLiteral("wrong pixels") : QStringLiteral("ok"));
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
