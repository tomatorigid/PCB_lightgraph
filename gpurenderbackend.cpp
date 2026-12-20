#include "gpurenderbackend.h"
#include "imageprocessor.h"
#include "regionmodel.h"

#include <QOpenGLContext>
#include <QOffscreenSurface>
#include <QOpenGLFunctions_4_3_Core>
#include <QOpenGLVersionFunctionsFactory>
#include <QOpenGLShaderProgram>
#include <QSurfaceFormat>
#include <QDebug>
#include <thread>
#include <QThread>
#include <QElapsedTimer>

#include <vector>
#include <algorithm>

namespace {

const char *kShaderSource = R"GLSL(
#version 430 core
layout(local_size_x = 16, local_size_y = 16) in;

layout(std430, binding = 0) readonly buffer SrcBuf { uint src[]; };
layout(std430, binding = 1) readonly buffer OwnerBuf { uint owners[]; };
layout(std430, binding = 2) readonly buffer ParamBuf { int params[]; };
layout(std430, binding = 3) readonly buffer MeshBuf { int meshes[]; };
layout(std430, binding = 4) writeonly buffer OutBuf { uint packedBytes[]; };

uniform int width;
uniform int height;
uniform int goldThresh, silkThresh, transThresh, copperThresh;
uniform int isWhiteMask, enableBare, bareGrayBinding;
uniform int bareMin, bareMax, similarity;
uniform int metalR, metalG, metalB, bareR, bareG, bareB;
uniform int finishMode, ospHue, satThresh, valThresh;
uniform uint compositeLut[32];

float hash01(int x, int y, int seed) {
    uint h = uint(x) * 374761393u + uint(y) * 668265263u + uint(seed) * 2246822519u;
    h ^= h >> 13; h *= 1274126177u; h ^= h >> 16;
    return float(h & 0xFFFFFFu) / float(0xFFFFFFu);
}

float valueNoise(float x, float y, int seed) {
    int ix = int(floor(x));
    int iy = int(floor(y));
    float fx = x - float(ix);
    float fy = y - float(iy);
    float sx = fx * fx * (3.0 - 2.0 * fx);
    float sy = fy * fy * (3.0 - 2.0 * fy);
    float a = hash01(ix, iy, seed);
    float b = hash01(ix + 1, iy, seed);
    float c = hash01(ix, iy + 1, seed);
    float d = hash01(ix + 1, iy + 1, seed);
    float top = a + (b - a) * sx;
    float bottom = c + (d - c) * sx;
    return top + (bottom - top) * sy;
}

bool meshDot(int x, int y, int tone, bool baseSilk, int shape, int arrangement, int polarity, int variation,
             float P, float ca, float sa, float lo, float hi, float bias) {
    float rx = float(x) * ca + float(y) * sa;
    float ry = -float(x) * sa + float(y) * ca;
    float row = floor(ry / P);
    float span = max(1.0, hi - lo);
    float exposure = clamp((float(tone) - lo) / span + bias, 0.0, 1.0);
    if (polarity == 1) exposure = 1.0 - exposure;
    float dotFill = baseSilk ? (1.0 - exposure) : exposure;
    if (dotFill <= 0.0) return false;
    float sizeScale = 1.0;
    if (variation > 0) {
        float field = valueNoise(rx / (P * 4.0), ry / (P * 4.0), 7);
        sizeScale = 1.0 + (float(variation) / 100.0) * (field - 0.5) * 1.5;
    }
    float baseCircleR = 0.0;
    if (shape == 0 || shape == 2) {
        const float kPi = 3.14159265;
        const float kQuarterPi = 0.78539816;
        const float kHalfSqrt2 = 0.70710678;
        if (dotFill <= kQuarterPi) {
            baseCircleR = P * sqrt(max(0.0, dotFill) / kPi);
        } else {
            float t = clamp((dotFill - kQuarterPi) / (1.0 - kQuarterPi), 0.0, 1.0);
            baseCircleR = P * (0.5 + (kHalfSqrt2 - 0.5) * t);
        }
    }
    // arrangement: 1=网格, 2=交错, 3=散乱 (0=自适应灰度由 CPU 侧执行)
    int range = (shape == 0 || shape == 2 || arrangement == 3 || variation > 0) ? 1 : 0;
    for (int dj = -range; dj <= range; ++dj) {
        float nr = row + float(dj);
        float nShift = (arrangement == 2 && (int(nr) & 1) == 1) ? P * 0.5 : 0.0;
        for (int di = -range; di <= range; ++di) {
            float nc = floor((rx + nShift) / P) + float(di);
            int nci = int(nc);
            int nri = int(nr);
            float njx = 0.0;
            float njy = 0.0;
            if (arrangement == 3) {
                njx = (hash01(nci, nri, 11) - 0.5) * P * 1.1;
                njy = (hash01(nci, nri, 23) - 0.5) * P * 1.1;
            }
            float ncx = (nc + 0.5) * P - nShift + njx;
            float ncy = (nr + 0.5) * P + njy;
            float ldx = rx - ncx;
            float ldy = ry - ncy;
            if (shape == 0 || shape == 2) {
                float r = baseCircleR * sizeScale;
                if (shape == 2) {
                    float ang = atan(ldy, ldx);
                    float seed = hash01(nci, nri, 31) * 6.283185;
                    float wobble = sin(ang * 3.0 + seed) * 0.16 + sin(ang * 5.0 + seed * 2.3) * 0.1;
                    r *= 1.0 + wobble * (0.6 + float(variation) / 200.0);
                }
                if (ldx * ldx + ldy * ldy <= r * r) return true;
            } else {
                float sx = ldx;
                float sy2 = ldy;
                if (shape == 3) {
                    float theta = (hash01(nci, nri, 43) - 0.5) * 0.9;
                    float c = cos(theta);
                    float s2 = sin(theta);
                    sx = ldx * c + ldy * s2;
                    sy2 = -ldx * s2 + ldy * c;
                }
                float halfSize = P * 0.5 * sqrt(max(0.0, dotFill)) * sizeScale;
                if (halfSize > 0.0) {
                    float n = (shape == 3) ? 2.0 + hash01(nci, nri, 57) * 2.2 : 1e6;
                    if (n > 100.0) {
                        if (abs(sx) <= halfSize && abs(sy2) <= halfSize) return true;
                    } else if (pow(abs(sx) / halfSize, n) + pow(abs(sy2) / halfSize, n) <= 1.0) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

void rgbToHsv(int r, int g, int b, out int h, out int s, out int v) {
    int maxv = max(r, max(g, b));
    int minv = min(r, min(g, b));
    v = maxv;
    if (maxv == 0) { h = -1; s = 0; return; }
    float delta = float(maxv - minv);
    s = int(round(delta / float(maxv) * 255.0));
    if (maxv == minv) { h = -1; return; }
    float hue;
    if (maxv == r) hue = 60.0 * float(g - b) / delta;
    else if (maxv == g) hue = 60.0 * float(b - r) / delta + 120.0;
    else hue = 60.0 * float(r - g) / delta + 240.0;
    if (hue < 0.0) hue += 360.0;
    // 必须与 QColor::hue() 对齐：Qt 内部是 qRound(h*100)/100（百分之一度取整后再截断到整度），
    // 直接用 round(hue) 只有约 54% 的颜色与之相同，会让色相判定的 CPU/GPU 结果不一致
    // （实测 ENIG 误分类约占满足阈值颜色总数的 0.26%）。
    h = int(round(hue * 100.0)) / 100;
}

int hueDistance(int a, int b) {
    // 任一侧无色相（灰色/黑色或未设置）一律视为不匹配，避免负数参与枚举运算。
    if (a < 0 || b < 0) return 360;
    int d = abs(a - b) % 360;
    return d > 180 ? 360 - d : d;
}

bool isMetal(int r, int g, int b, int pixelGold) {
    if (pixelGold < 0) return true;
    if (pixelGold >= 360) return false;
    int h, s, v;
    rgbToHsv(r, g, b, h, s, v);
    if (finishMode == 1) {
        // 与 CPU 路径一致：喷锡银色仅按低饱和度判定，饱和蓝/紫/青不属于金属。
        return s < 40 && (v > pixelGold);
    }
    if (finishMode == 2) {
        return (hueDistance(h, ospHue) < 25 && s > satThresh && v > valThresh);
    }
    return (hueDistance(h, pixelGold) < 25 && s > satThresh && v > valThresh);
}

// 单像素分类：返回一个字节，bit0..4 即合成 LUT 下标（metal/bare/maskOpen/copperUnderMask/silk），
// bit5 为底层开窗。四个像素打包进一个 uint 回读，把 5 张 32 位平面（47MB）压缩到 2.4MB。
uint classify(int px, int py) {
    int idx = py * width + px;
    uint pixel = src[idx];
    int r = int((pixel >> 16) & 255u);
    int g = int((pixel >> 8) & 255u);
    int b = int(pixel & 255u);
    int gray = (r * 11 + g * 16 + b * 5) >> 5;

    uint owner = owners[idx];
    int base = int(owner) * 10;
    int pixelGold = params[base + 0];
    int pixelSilk = params[base + 1];
    int pixelTrans = params[base + 2];
    int rawCopper = params[base + 3];
    int pixelCopper = (rawCopper < 0) ? -1 : ((rawCopper >= 256) ? 256 : clamp(rawCopper, 0, 254));
    int pixelBareMin = params[base + 4];
    int pixelBareMax = params[base + 5];
    int pixelSimilarity = params[base + 6];

    bool metal = isMetal(r, g, b, pixelGold);
    bool baseSilk = false;
    if (!metal) {
        if (pixelSilk < 0) baseSilk = true;
        else if (pixelSilk < 256) baseSilk = (isWhiteMask == 1 ? (gray < (255 - pixelSilk)) : (gray > pixelSilk));
    }
    bool silk = baseSilk;

    // 网点（区域或全局）：meshes[owner*10 + k]；arrangement==0（自适应灰度）由 CPU 后处理执行
    int mb = base;
    if (meshes[mb + 0] == 1 && !metal) {
        int shape = meshes[mb + 1];
        int arrangement = meshes[mb + 2];
        int pitch = max(2, meshes[mb + 3]);
        int angle = meshes[mb + 4];
        int jitter = clamp(meshes[mb + 5], -100, 100);
        int grayMin = meshes[mb + 6];
        int grayMax = meshes[mb + 7];
        int polarity = meshes[mb + 8];
        int variation = clamp(meshes[mb + 9], 0, 100);
        int tone = (isWhiteMask == 1) ? (255 - gray) : gray;
        float rad = float(clamp(angle, 0, 359)) * 3.14159265 / 180.0;
        float P = float(pitch);
        float lo = float(clamp(min(grayMin, grayMax), 0, 100)) * 255.0 / 100.0;
        float hi = float(clamp(max(grayMin, grayMax), 0, 100)) * 255.0 / 100.0;
        float bias = float(jitter) / 100.0;
        if (arrangement != 0 && float(tone) >= lo) {
            bool inDot = meshDot(px, py, tone, baseSilk, clamp(shape, 0, 3), clamp(arrangement, 1, 3),
                                 clamp(polarity, 0, 1), variation, P, cos(rad), sin(rad), lo, hi, bias);
            silk = baseSilk ? !inDot : inDot;
        }
    }

    bool copperUnderMask = false;
    if (!metal && !silk && !baseSilk) {
        if (pixelCopper < 0) copperUnderMask = true;
        else if (pixelCopper < 256) copperUnderMask = (isWhiteMask == 1 ? (gray < pixelCopper) : (gray > pixelCopper));
    }
    bool bare = false;
    if (enableBare == 1 && !metal) {
        if (bareGrayBinding == 1) {
            int grayPct = (gray * 200 + 255) / 510;
            bare = (grayPct >= pixelBareMin && grayPct <= pixelBareMax);
        } else {
            int dr = r - bareR;
            int dg = g - bareG;
            int db = b - bareB;
            float dist = sqrt(float(dr * dr + dg * dg + db * db));
            float maxDist = sqrt(3.0 * 255.0 * 255.0);
            int sim = int(round((1.0 - dist / maxDist) * 100.0));
            sim = clamp(sim, 0, 100);
            bare = (sim >= pixelSimilarity);
        }
    }
    if (bare) copperUnderMask = false;

    bool bottomOpen = (gray > pixelTrans);
    bool maskOpen = metal || (silk && isWhiteMask != 1) || bare;

    uint lutIndex = uint((metal ? 16 : 0) | (bare ? 8 : 0) | (maskOpen ? 4 : 0)
                       | (copperUnderMask ? 2 : 0) | (silk ? 1 : 0));
    return lutIndex | (bottomOpen ? 32u : 0u);
}

void main() {
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    int baseX = p.x * 4;
    if (baseX >= width || p.y >= height) return;
    uint word = 0u;
    for (int k = 0; k < 4; ++k) {
        int x = baseX + k;
        uint v = (x < width) ? classify(x, p.y) : 0u;
        word |= v << (k * 8);
    }
    packedBytes[p.y * ((width + 3) / 4) + p.x] = word;
}
)GLSL";

} // namespace

struct GpuRenderBackend::Impl {
    QOpenGLContext *context = nullptr;
    QOffscreenSurface *surface = nullptr;
    QOpenGLFunctions_4_3_Core *gl = nullptr;
    QOpenGLShaderProgram *program = nullptr;
    GLuint buffers[5] = {0, 0, 0, 0, 0};
    bool initialized = false;
    bool failed = false;
    QString device;
    QString error;
    int bufferBytes = 0;
    // 输入上传缓存：同一张源图/同一份区域归属重复渲染时不必重传。
    int cachedW = 0;
    int cachedH = 0;
    qint64 cachedSrcKey = -1;
    quint64 cachedOwnersRevision = ~0ull;
    int cachedOwnersSize = -1;

    bool ensureInitialized();
    bool buildProgram();
};

bool GpuRenderBackend::Impl::buildProgram() {
    program = new QOpenGLShaderProgram;
    if (!program->addShaderFromSourceCode(QOpenGLShader::Compute, kShaderSource)) {
        error = QStringLiteral("shader-compile: ") + program->log();
        qWarning() << "GPU 计算着色器编译失败:" << program->log();
        return false;
    }
    if (!program->link()) {
        error = QStringLiteral("shader-link: ") + program->log();
        qWarning() << "GPU 计算着色器链接失败:" << program->log();
        return false;
    }
    gl->glGenBuffers(5, buffers);
    return true;
}

bool GpuRenderBackend::Impl::ensureInitialized() {
    if (initialized) return !failed;
    if (failed) return false;
    initialized = true;

    QSurfaceFormat format;
    format.setVersion(4, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    context = new QOpenGLContext;
    context->setFormat(format);
    if (!context->create()) {
        error = QStringLiteral("context-create-failed");
        qWarning() << "GPU 后端不可用：无法创建 OpenGL 4.3 上下文";
        failed = true;
        return false;
    }
    surface = new QOffscreenSurface;
    surface->setFormat(context->format());
    surface->create();
    if (!context->makeCurrent(surface)) {
        error = QStringLiteral("make-current-failed");
        qWarning() << "GPU 后端不可用：无法激活 OpenGL 上下文";
        failed = true;
        return false;
    }
    gl = QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_4_3_Core>(context);
    if (!gl || !gl->initializeOpenGLFunctions()) {
        error = QStringLiteral("functions-missing");
        qWarning() << "GPU 后端不可用：OpenGL 4.3 函数集缺失";
        failed = true;
        return false;
    }
    device = QString::fromLatin1(reinterpret_cast<const char *>(gl->glGetString(GL_RENDERER)));
    if (!buildProgram()) {
        failed = true;
        return false;
    }
    context->doneCurrent();
    return true;
}

GpuRenderBackend &GpuRenderBackend::instance() {
    static GpuRenderBackend backend;
    return backend;
}

GpuRenderBackend::GpuRenderBackend() : d(new Impl) {}

GpuRenderBackend::~GpuRenderBackend() {
    if (d) {
        if (d->context) {
            d->context->makeCurrent(d->surface);
            if (d->gl) d->gl->glDeleteBuffers(5, d->buffers);
            delete d->program;
            d->context->doneCurrent();
        }
        delete d->surface;
        delete d->context;
        delete d;
    }
}

bool GpuRenderBackend::supported() {
    return instance().d->ensureInitialized();
}

QString GpuRenderBackend::deviceName() {
    if (!instance().d->ensureInitialized()) return QString();
    return instance().d->device;
}

QString GpuRenderBackend::lastError() {
    return instance().d->error;
}

void GpuRenderBackend::releaseCaches() {
    if (!d || !d->initialized || d->failed || !d->context || !d->surface || !d->gl) return;
    if (!d->context->makeCurrent(d->surface)) return;
    d->gl->glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    for (GLuint i = 0; i < 5; ++i)
        d->gl->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i, 0);
    d->gl->glDeleteBuffers(5, d->buffers);
    d->gl->glGenBuffers(5, d->buffers);
    d->cachedW = 0;
    d->cachedH = 0;
    d->cachedSrcKey = -1;
    d->cachedOwnersRevision = ~0ull;
    d->cachedOwnersSize = -1;
    d->context->doneCurrent();
}

bool GpuRenderBackend::render(int w, int h, qint64 srcKey, const QRgb *src,
                              const QString &finishType,
                              int goldThresh, int silkThresh, int transThresh, int copperThresh,
                              bool isWhiteMask, bool enableBareSubstrate, bool bareGrayBinding,
                              int bareMin, int bareMax, int similarity,
                              const QRgb *compositeLut,
                              const Regions::RenderContext *regions,
                              const Regions::Mesh *globalMesh,
                              QImage &outCopper, QImage &outMask, QImage &outSilk, QImage &outBottom, QImage &outComposite) {
    // 测试用故障注入（仅当显式设置 PCBLG_TEST_FORCE_GPU_FAIL 时生效）：模拟 GPU 路径失败，
    // 用于验证 ImageProcessor 能否记录错误并回落到 CPU 且输出正确。正常使用不设置该变量。
    if (qEnvironmentVariableIsSet("PCBLG_TEST_FORCE_GPU_FAIL")) {
        d->error = QStringLiteral("forced-gpu-failure-for-test");
        return false;
    }
    if (!d->ensureInitialized()) return false;
    if (w <= 0 || h <= 0 || !src || !compositeLut) return false;
    if (!d->context->makeCurrent(d->surface)) return false;
    QOpenGLFunctions_4_3_Core *gl = d->gl;
    // 只在进入本次渲染前清掉历史错误；之后每次上传/绑定立即检查，失败必须回落 CPU，
    // 不能像旧实现那样在提交计算前统一清空错误把显存不足等失败吞掉。
    while (gl->glGetError() != GL_NO_ERROR) {
    }
    auto glFailed = [&](const char *stage) {
        const GLenum err = gl->glGetError();
        if (err == GL_NO_ERROR) return false;
        d->error = QStringLiteral("%1-gl-error-%2").arg(QString::fromLatin1(stage)).arg(err);
        d->context->doneCurrent();
        return true;
    };

    const int n = w * h;
    const int bytesPerPlane = n * int(sizeof(quint32));

    // 区域参数表：每个 owner id 一份（10 个 int），owner 0 用全局默认值。
    quint32 maxId = 0;
    if (regions) {
        for (auto it = regions->parameters.constBegin(); it != regions->parameters.constEnd(); ++it)
            maxId = std::max(maxId, it.key());
        for (auto it = regions->meshes.constBegin(); it != regions->meshes.constEnd(); ++it)
            maxId = std::max(maxId, it.key());
    }
    // 区域 id 来自工程文件，可以是稀疏的大整数。参数表按 maxId+1 连续分配，
    // 且着色器用 int(owner)*10 寻址；id 过大时直接放弃 GPU 路径，由 CPU 按 QHash 精确查找，
    // 避免巨量分配或有符号溢出导致的越界读。
    constexpr quint32 kMaxGpuRegionId = 65535;
    if (maxId > kMaxGpuRegionId) {
        d->context->doneCurrent();
        return false;
    }
    const int regionCount = int(maxId) + 1;
    std::vector<qint32> params(size_t(regionCount) * 10);
    std::vector<qint32> meshes(size_t(regionCount) * 10);
    for (int id = 0; id < regionCount; ++id) {
        const Regions::Parameters *local = nullptr;
        if (regions) {
            auto it = regions->parameters.constFind(quint32(id));
            if (it != regions->parameters.constEnd()) local = &it.value();
        }
        qint32 *dst = params.data() + size_t(id) * 10;
        if (local) {
            for (int k = 0; k < Regions::ParameterCount; ++k) dst[k] = (*local)[k];
            // 与 CPU 路径一致：局部基材灰度上下限交叉时先排序，保证比较区间有效。
            if (dst[Regions::BareMin] > dst[Regions::BareMax])
                std::swap(dst[Regions::BareMin], dst[Regions::BareMax]);
            for (int k = Regions::ParameterCount; k < 10; ++k) dst[k] = 0;
        } else {
            dst[Regions::Gold] = goldThresh;
            dst[Regions::Silk] = silkThresh;
            dst[Regions::Trans] = transThresh;
            dst[Regions::Copper] = copperThresh;
            dst[Regions::BareMin] = bareMin;
            dst[Regions::BareMax] = bareMax;
            dst[Regions::BareSimilarity] = similarity;
            for (int k = Regions::ParameterCount; k < 10; ++k) dst[k] = 0;
        }

        // 所有网点排列方式（自适应/网格/交错/散乱）统一由 ImageProcessor::applyHalftone
        // 在边缘操作、曲线平滑、细碎小点之后执行，确保裸露金属（含金属勾线）零干扰。
        Q_UNUSED(globalMesh);
        qint32 *mdst = meshes.data() + size_t(id) * 10;
        for (int k = 0; k < 10; ++k) mdst[k] = 0;
    }

    // src：像素按 uint 上传（QImage RGB32 每像素 4 字节）。
    const bool sizeChanged = (d->cachedW != w || d->cachedH != h);
    const bool srcChanged = sizeChanged || d->cachedSrcKey != srcKey;
    if (srcChanged) {
        gl->glBindBuffer(GL_SHADER_STORAGE_BUFFER, d->buffers[0]);
        if (sizeChanged) gl->glBufferData(GL_SHADER_STORAGE_BUFFER, bytesPerPlane, src, GL_DYNAMIC_DRAW);
        else gl->glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, bytesPerPlane, src);
        if (glFailed("upload-src")) return false;
        d->cachedSrcKey = srcKey;
    }
    const int ownersSize = regions ? int(regions->owners.size()) : 0;
    const quint64 ownersRevision = regions ? regions->revision : 0;
    if (srcChanged || sizeChanged
        || d->cachedOwnersRevision != ownersRevision || d->cachedOwnersSize != ownersSize) {
        gl->glBindBuffer(GL_SHADER_STORAGE_BUFFER, d->buffers[1]);
        if (sizeChanged) gl->glBufferData(GL_SHADER_STORAGE_BUFFER, bytesPerPlane, nullptr, GL_DYNAMIC_DRAW);
        if (ownersSize > 0) {
            const int copyBytes = qMin(ownersSize * int(sizeof(quint32)), bytesPerPlane);
            gl->glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, copyBytes, regions->owners.constData());
        } else {
            std::vector<quint32> zeros(size_t(n), 0u);
            gl->glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, bytesPerPlane, zeros.data());
        }
        if (glFailed("upload-owners")) return false;
        d->cachedOwnersRevision = ownersRevision;
        d->cachedOwnersSize = ownersSize;
    }
    gl->glBindBuffer(GL_SHADER_STORAGE_BUFFER, d->buffers[2]);
    gl->glBufferData(GL_SHADER_STORAGE_BUFFER, GLsizeiptr(params.size() * sizeof(qint32)), params.data(), GL_DYNAMIC_DRAW);
    if (glFailed("upload-params")) return false;
    gl->glBindBuffer(GL_SHADER_STORAGE_BUFFER, d->buffers[3]);
    gl->glBufferData(GL_SHADER_STORAGE_BUFFER, GLsizeiptr(meshes.size() * sizeof(qint32)), meshes.data(), GL_DYNAMIC_DRAW);
    if (glFailed("upload-meshes")) return false;
    gl->glBindBuffer(GL_SHADER_STORAGE_BUFFER, d->buffers[4]);
    const int packedWords = ((w + 3) / 4) * h;
    if (sizeChanged) {
        gl->glBufferData(GL_SHADER_STORAGE_BUFFER, GLsizeiptr(size_t(packedWords) * sizeof(quint32)),
                         nullptr, GL_DYNAMIC_DRAW);
        if (glFailed("alloc-output")) return false;
    }
    d->cachedW = w;
    d->cachedH = h;

    for (int i = 0; i < 5; ++i) gl->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, GLuint(i), d->buffers[i]);
    if (glFailed("bind-ssbo")) return false;

    if (!d->program->bind()) {
        d->error = QStringLiteral("program-bind-failed");
        d->context->doneCurrent();
        return false;
    }
    d->program->setUniformValue("width", w);
    d->program->setUniformValue("height", h);
    d->program->setUniformValue("isWhiteMask", isWhiteMask ? 1 : 0);
    d->program->setUniformValue("enableBare", enableBareSubstrate ? 1 : 0);
    d->program->setUniformValue("bareGrayBinding", bareGrayBinding ? 1 : 0);
    d->program->setUniformValue("bareMin", bareMin);
    d->program->setUniformValue("bareMax", bareMax);
    d->program->setUniformValue("similarity", similarity);
    const QColor bareColor = ImageProcessor::getBareSubstrateColor();
    d->program->setUniformValue("bareR", bareColor.red());
    d->program->setUniformValue("bareG", bareColor.green());
    d->program->setUniformValue("bareB", bareColor.blue());
    // 表面处理模式：0=沉金，1=喷锡，2=OSP（与 ImageProcessor::isMetal 的分支一致）。
    d->program->setUniformValue("finishMode", finishType.contains(QStringLiteral("喷锡")) ? 1
        : (finishType.contains(QStringLiteral("OSP")) ? 2 : 0));
    d->program->setUniformValue("ospHue", ImageProcessor::getCustomOspColor().hue());
    // isMetal 的默认饱和/明度阈值（与 ImageProcessor::isMetal 的默认参数一致）。
    d->program->setUniformValue("satThresh", 50);
    d->program->setUniformValue("valThresh", 70);
    d->program->setUniformValueArray("compositeLut", compositeLut, 32);
    gl->glDispatchCompute(GLuint((((w + 3) / 4) + 15) / 16), GLuint((h + 15) / 16), 1);
    gl->glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    gl->glFinish();
    d->program->release();

    // 回读打包字节（每像素 1 字节，4 像素一个 uint），再在 CPU 上展开成 5 张 RGB32 图层。
    const int words = (w + 3) / 4;
    std::vector<quint32> packed(size_t(words) * size_t(h));
    gl->glBindBuffer(GL_SHADER_STORAGE_BUFFER, d->buffers[4]);
    gl->glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0,
                           GLsizeiptr(packed.size() * sizeof(quint32)), packed.data());
    gl->glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    const GLenum renderError = gl->glGetError();
    d->context->doneCurrent();
    if (renderError != GL_NO_ERROR) {
        d->error = QStringLiteral("render-gl-error-%1").arg(renderError);
        return false;
    }

    QImage images[5] = {
        QImage(w, h, QImage::Format_RGB32), QImage(w, h, QImage::Format_RGB32),
        QImage(w, h, QImage::Format_RGB32), QImage(w, h, QImage::Format_RGB32),
        QImage(w, h, QImage::Format_RGB32)};
    auto unpackBand = [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const quint32 *srcRow = packed.data() + size_t(y) * size_t(words);
            QRgb *copper = reinterpret_cast<QRgb *>(images[0].scanLine(y));
            QRgb *mask = reinterpret_cast<QRgb *>(images[1].scanLine(y));
            QRgb *silk = reinterpret_cast<QRgb *>(images[2].scanLine(y));
            QRgb *bottom = reinterpret_cast<QRgb *>(images[3].scanLine(y));
            QRgb *composite = reinterpret_cast<QRgb *>(images[4].scanLine(y));
            for (int x = 0; x < w; x += 4) {
                const quint32 word = srcRow[x >> 2];
                for (int k = 0; k < 4 && x + k < w; ++k) {
                    const int v = int((word >> (k * 8)) & 0xFFu);
                    const int lut = v & 31;
                    copper[x + k] = ((v & 16) || (v & 2)) ? 0xFFFFFFFFu : 0xFF000000u;
                    mask[x + k] = (v & 4) ? 0xFFFFFFFFu : 0xFF000000u;
                    silk[x + k] = ((v & 1) && !(v & 8)) ? 0xFFFFFFFFu : 0xFF000000u;
                    bottom[x + k] = (v & 32) ? 0xFFFFFFFFu : 0xFF000000u;
                    composite[x + k] = compositeLut[lut];
                }
            }
        }
    };
    const int bandCount = std::max(1, std::min(8, QThread::idealThreadCount()));
    if (h < 64 || bandCount == 1) {
        unpackBand(0, h);
    } else {
        const int rowsPerBand = (h + bandCount - 1) / bandCount;
        std::vector<std::thread> workers;
        workers.reserve(size_t(bandCount));
        for (int band = 0; band < bandCount; ++band) {
            const int y0 = band * rowsPerBand;
            const int y1 = std::min(h, y0 + rowsPerBand);
            if (y0 >= y1) break;
            workers.emplace_back(unpackBand, y0, y1);
        }
        for (std::thread &worker : workers) worker.join();
    }

    outCopper = images[0];
    outMask = images[1];
    outSilk = images[2];
    outBottom = images[3];
    outComposite = images[4];
    d->error.clear();
    return true;
}
