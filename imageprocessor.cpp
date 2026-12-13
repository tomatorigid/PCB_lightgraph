#include "imageprocessor.h"
#include "gpurenderbackend.h"
#include <cmath>
#include <limits>
#include <QPainter>
#include <QDebug>
#include <QThread>
#include <thread>
#include <vector>

namespace {
static QColor blendColor(const QColor& base, const QColor& top, int topWeight255) {
    int baseWeight255 = 255 - topWeight255;
    return QColor(
        (base.red() * baseWeight255 + top.red() * topWeight255) / 255,
        (base.green() * baseWeight255 + top.green() * topWeight255) / 255,
        (base.blue() * baseWeight255 + top.blue() * topWeight255) / 255);
}

static int colorSimilarityPercent(const QColor& a, const QColor& b) {
    const int dr = a.red() - b.red();
    const int dg = a.green() - b.green();
    const int db = a.blue() - b.blue();
    const double dist = std::sqrt(static_cast<double>(dr * dr + dg * dg + db * db));
    const double maxDist = std::sqrt(3.0 * 255.0 * 255.0);
    const double similarity = (1.0 - dist / maxDist) * 100.0;
    return qBound(0, static_cast<int>(std::round(similarity)), 100);
}

struct MeshRuntime {
    double pitch = 8.0, ca = 1.0, sa = 0.0;
    int shape = 0, arrangement = 0, polarity = 0, variation = 0;
    double lo = 0.0, hi = 255.0, bias = 0.0;
};

// 确定性哈希噪声：同一格永远得到同一扰动，避免预览抖动闪烁。
static double meshHash01(int x, int y, int seed) {
    quint32 h = quint32(x) * 374761393u + quint32(y) * 668265263u + quint32(seed) * 2246822519u;
    h ^= h >> 13; h *= 1274126177u; h ^= h >> 16;
    return (h & 0xFFFFFFu) / double(0xFFFFFFu);
}

// 低频值噪声：用来让斑点大小在画面中缓缓起伏（有地方大、有地方小）。
static double meshValueNoise(double x, double y, int seed) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    const double fx = x - ix, fy = y - iy;
    const double sx = fx * fx * (3.0 - 2.0 * fx), sy = fy * fy * (3.0 - 2.0 * fy);
    const double a = meshHash01(ix, iy, seed), b = meshHash01(ix + 1, iy, seed);
    const double c = meshHash01(ix, iy + 1, seed), d = meshHash01(ix + 1, iy + 1, seed);
    const double top = a + (b - a) * sx, bottom = c + (d - c) * sx;
    return top + (bottom - top) * sy;
}

static MeshRuntime prepareMeshRuntime(const Regions::Mesh& mesh) {
    MeshRuntime rt;
    rt.pitch = qMax(2, mesh.pitch);
    const double rad = qBound(0, mesh.angle, 359) * 3.14159265358979323846 / 180.0;
    rt.ca = std::cos(rad); rt.sa = std::sin(rad);
    rt.shape = qBound(0, mesh.shape, 3);
    rt.arrangement = qBound(0, mesh.arrangement, 3);
    rt.variation = qBound(0, mesh.variation, 100);
    rt.polarity = qBound(0, mesh.polarity, 1);
    // 灰度窗口：只有达到下限的像素才进入网点处理，[下限,上限] 被拉伸成完整的网点开度。
    const int loPct = qBound(0, qMin(mesh.grayMin, mesh.grayMax), 100);
    const int hiPct = qBound(0, qMax(mesh.grayMin, mesh.grayMax), 100);
    rt.lo = loPct * 255.0 / 100.0;
    rt.hi = hiPct * 255.0 / 100.0;
    // 抖动灰度：带正负的整体曝光补偿（正=点更大更实，负=变稀薄）。
    rt.bias = qBound(-100, mesh.jitter, 100) / 100.0;
    return rt;
}

// 返回 true 表示该像素落在网点斑点内（以原本区域为底，叠加相反材料的网点）：
// 原为丝印 -> 添加阻焊网点（占比 1 - exposure）；原为阻焊 -> 添加丝印网点（占比 exposure），
// 同一灰度下两种模式的等效丝印覆盖率均为 exposure，且区域边缘自然裁切不做防溢出。
static bool meshDotAt(int x, int y, int tone, bool baseSilk, const MeshRuntime& rt) {
    const double P = rt.pitch;
    const double rx = x * rt.ca + y * rt.sa;
    const double ry = -x * rt.sa + y * rt.ca;
    const double row = std::floor(ry / P);
    const double span = qMax(1.0, rt.hi - rt.lo);
    double exposure = qBound(0.0, (tone - rt.lo) / span + rt.bias, 1.0);
    if (rt.polarity) exposure = 1.0 - exposure;  // 反转极性：点与背景互换颜色
    const double dotFill = baseSilk ? (1.0 - exposure) : exposure;
    if (dotFill <= 0.0) return false;
    // 斑点起伏：低频噪声让局部斑点整体变大或变小（有的地方大斑点、有的地方小斑点）。
    double sizeScale = 1.0;
    if (rt.variation > 0) {
        const double field = meshValueNoise(rx / (P * 4.0), ry / (P * 4.0), 7);
        sizeScale = 1.0 + (rt.variation / 100.0) * (field - 0.5) * 1.5;
    }

    // 圆形网点做面积等价映射：dotFill <= pi/4 时半径 r = P*sqrt(dotFill/pi)（精确等于面积占比），
    // dotFill > pi/4 时平滑过渡到 P/sqrt(2)（满格无死角），保证丝印底/阻焊底在同灰度下等效灰度一致。
    auto circleBaseRadius = [P](double fill) -> double {
        constexpr double kPi = 3.14159265358979323846;
        constexpr double kQuarterPi = kPi * 0.25;
        constexpr double kHalfSqrt2 = 0.7071067811865475;
        if (fill <= kQuarterPi) return P * std::sqrt(qMax(0.0, fill) / kPi);
        const double t = qBound(0.0, (fill - kQuarterPi) / (1.0 - kQuarterPi), 1.0);
        return P * (0.5 + (kHalfSqrt2 - 0.5) * t);
    };

    // arrangement: 1=网格, 2=交错, 3=散乱 (0=自适应灰度由 applyAdaptiveHalftone 执行)
    const int radiusRange = (rt.shape == 0 || rt.shape == 2 || rt.arrangement == 3 || rt.variation > 0) ? 1 : 0;
    for (int dj = -radiusRange; dj <= radiusRange; ++dj) {
        const double nr = row + dj;
        const double nShift = (rt.arrangement == 2 && (int(nr) & 1)) ? P * 0.5 : 0.0;
        for (int di = -radiusRange; di <= radiusRange; ++di) {
            const double nc = std::floor((rx + nShift) / P) + di;
            const int nci = int(nc), nri = int(nr);
            double njx = 0.0, njy = 0.0;
            if (rt.arrangement == 3) {
                njx = (meshHash01(nci, nri, 11) - 0.5) * P * 1.1;
                njy = (meshHash01(nci, nri, 23) - 0.5) * P * 1.1;
            }
            const double ncx = (nc + 0.5) * P - nShift + njx;
            const double ncy = (nr + 0.5) * P + njy;
            const double ldx = rx - ncx, ldy = ry - ncy;

            if (rt.shape == 0 || rt.shape == 2) {
                double r = circleBaseRadius(dotFill) * sizeScale;
                if (rt.shape == 2) {
                    const double ang = std::atan2(ldy, ldx);
                    const double seed = meshHash01(nci, nri, 31) * 6.283185;
                    const double wobble = std::sin(ang * 3.0 + seed) * 0.16 + std::sin(ang * 5.0 + seed * 2.3) * 0.1;
                    r *= 1.0 + wobble * (0.6 + rt.variation / 200.0);
                }
                if (ldx * ldx + ldy * ldy <= r * r) return true;
            } else {
                double sx = ldx, sy2 = ldy;
                if (rt.shape == 3) {
                    const double theta = (meshHash01(nci, nri, 43) - 0.5) * 0.9;
                    const double c = std::cos(theta), s2 = std::sin(theta);
                    sx = ldx * c + ldy * s2;
                    sy2 = -ldx * s2 + ldy * c;
                }
                const double half = P * 0.5 * std::sqrt(qMax(0.0, dotFill)) * sizeScale;
                if (half > 0.0) {
                    const double n = (rt.shape == 3) ? 2.0 + meshHash01(nci, nri, 57) * 2.2 : 1e6;
                    if (n > 100.0) {
                        if (std::abs(sx) <= half && std::abs(sy2) <= half) return true;
                    } else if (std::pow(std::abs(sx) / half, n) + std::pow(std::abs(sy2) / half, n) <= 1.0) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

// 自适应灰度网点（arrangement == 0）：
// - 严格保护沉金/金属像素与裸露基材像素（绝对不改写也不产生虚假沉金）
// - 以原本区域为底，叠加相反材料网点（原丝印加阻焊点，原阻焊加丝印点）
// - 网点位置（按灰度质心+蓝噪误差扩散）与大小（随间距与局部灰度共同自适应）均不拘泥于整齐网格，
//   间距越大网点越大、间距越小网点越细密，精确还原局部灰度且区域边缘自然裁切不做防溢出。
static void applyHalftoneImpl(
    const QImage& srcImage,
    bool isWhiteMask,
    int globalSilkThresh,
    QRgb silkCompRgb,
    QRgb maskCompRgb,
    const Regions::RenderContext* regions,
    const Regions::Mesh* globalMesh,
    QImage& outCopper,
    QImage& outMask,
    QImage& outSilk,
    QImage& outCompositeBase)
{
    std::vector<std::pair<quint32, Regions::Mesh>> adaptiveJobs;
    QMap<quint32, MeshRuntime> patternJobs;
    auto isSilkForced = [&](quint32 owner) -> bool {
        int pixelSilk = globalSilkThresh;
        if (regions) {
            auto it = regions->parameters.constFind(owner);
            if (it != regions->parameters.constEnd()) pixelSilk = it.value()[Regions::Silk];
        }
        return pixelSilk < 0 || pixelSilk >= Regions::SilkDisableThreshold;
    };
    auto registerMesh = [&](quint32 owner, const Regions::Mesh& mesh) {
        if (!mesh.enabled || isSilkForced(owner)) return;
        if (mesh.arrangement == 0) {
            adaptiveJobs.emplace_back(owner, mesh);
        } else {
            patternJobs.insert(owner, prepareMeshRuntime(mesh));
        }
    };
    if (globalMesh && globalMesh->enabled) {
        registerMesh(0u, *globalMesh);
    }
    if (regions) {
        for (auto it = regions->meshes.constBegin(); it != regions->meshes.constEnd(); ++it) {
            if (it.key() == 0) continue;
            registerMesh(it.key(), it.value());
        }
    }
    if (adaptiveJobs.empty() && patternJobs.empty()) return;

    const int w = srcImage.width();
    const int h = srcImage.height();
    if (w <= 0 || h <= 0) return;
    if (outCopper.width() != w || outCopper.height() != h ||
        outMask.width() != w || outMask.height() != h ||
        outSilk.width() != w || outSilk.height() != h ||
        outCompositeBase.width() != w || outCompositeBase.height() != h) {
        return;
    }
    const size_t total = size_t(w) * size_t(h);

    // 提前触发写时复制分离，后续多线程分带只操作原始缓冲区指针。
    QRgb *copperBits = reinterpret_cast<QRgb *>(outCopper.bits());
    QRgb *maskBits = reinterpret_cast<QRgb *>(outMask.bits());
    QRgb *silkBits = reinterpret_cast<QRgb *>(outSilk.bits());
    QRgb *compBits = reinterpret_cast<QRgb *>(outCompositeBase.bits());
    const QRgb *srcBits = reinterpret_cast<const QRgb *>(srcImage.constBits());
    const qsizetype copperBpl = outCopper.bytesPerLine() / qsizetype(sizeof(QRgb));
    const qsizetype maskBpl = outMask.bytesPerLine() / qsizetype(sizeof(QRgb));
    const qsizetype silkBpl = outSilk.bytesPerLine() / qsizetype(sizeof(QRgb));
    const qsizetype compBpl = outCompositeBase.bytesPerLine() / qsizetype(sizeof(QRgb));
    const qsizetype srcBpl = srcImage.bytesPerLine() / qsizetype(sizeof(QRgb));

    // 一次提取源图明度与最终底材身份：bit0=metal(裸露沉金/金属及金属勾线), bit1=bare(裸露基材), bit2=baseSilk(原丝印)
    std::vector<quint8> baseFlags(total, 0);
    std::vector<quint8> toneBuf(total, 0);
    for (int y = 0; y < h; ++y) {
        const QRgb *lineC = copperBits + qsizetype(y) * copperBpl;
        const QRgb *lineM = maskBits + qsizetype(y) * maskBpl;
        const QRgb *lineS = silkBits + qsizetype(y) * silkBpl;
        const QRgb *lineSrc = srcBits + qsizetype(y) * srcBpl;
        quint8 *dstF = baseFlags.data() + size_t(y) * size_t(w);
        quint8 *dstT = toneBuf.data() + size_t(y) * size_t(w);
        for (int x = 0; x < w; ++x) {
            const bool cOn = (lineC[x] & 0xFFu) > 128u;
            const bool mOn = (lineM[x] & 0xFFu) > 128u;
            const bool sOn = (lineS[x] & 0xFFu) > 128u;
            const bool isMetal = cOn && mOn;
            const bool isBare = !cOn && mOn && !sOn;
            dstF[x] = quint8((isMetal ? 1u : 0u) | (isBare ? 2u : 0u) | (sOn ? 4u : 0u));
            const QRgb p = lineSrc[x];
            const int gray = (qRed(p) * 11 + qGreen(p) * 16 + qBlue(p) * 5) >> 5;
            dstT[x] = quint8(isWhiteMask ? (255 - gray) : gray);
        }
    }

    const bool hasOwners = regions && !regions->owners.isEmpty() && regions->owners.size() == int(total);
    const quint32 *ownersPtr = hasOwners ? regions->owners.constData() : nullptr;
    const QRgb silkMaskVal = isWhiteMask ? 0xFF000000u : 0xFFFFFFFFu;

    // 1) 规则/交错/散乱排列（arrangement == 1/2/3）：多线程并行写入，同样严格跳过裸露金属与裸露基材。
    if (!patternJobs.isEmpty()) {
        auto runPatternBand = [&](int y0, int y1) {
            quint32 prevOwner = std::numeric_limits<quint32>::max();
            const MeshRuntime* activeRt = nullptr;
            for (int y = y0; y < y1; ++y) {
                const size_t rowBase = size_t(y) * size_t(w);
                QRgb *lineC = copperBits + qsizetype(y) * copperBpl;
                QRgb *lineM = maskBits + qsizetype(y) * maskBpl;
                QRgb *lineS = silkBits + qsizetype(y) * silkBpl;
                QRgb *lineComp = compBits + qsizetype(y) * compBpl;
                for (int x = 0; x < w; ++x) {
                    const size_t idx = rowBase + size_t(x);
                    const quint32 owner = hasOwners ? ownersPtr[idx] : 0u;
                    if (owner != prevOwner) {
                        prevOwner = owner;
                        auto it = patternJobs.constFind(owner);
                        activeRt = (it == patternJobs.constEnd()) ? nullptr : &it.value();
                    }
                    if (!activeRt) continue;
                    const quint8 fl = baseFlags[idx];
                    if (fl & 3u) continue; // 严禁影响裸露金属（含金属勾线）或裸露基材
                    const int tone = int(toneBuf[idx]);
                    if (double(tone) < activeRt->lo) continue;
                    const bool baseSilk = (fl & 4u) != 0;
                    if (!meshDotAt(x, y, tone, baseSilk, *activeRt)) continue;
                    // 打点只切换阻焊色与丝印色，铜层置 0 以确保绝不产生金属色网点。
                    const bool newSilk = !baseSilk;
                    lineC[x] = 0xFF000000u;
                    lineM[x] = newSilk ? silkMaskVal : 0xFF000000u;
                    lineS[x] = newSilk ? 0xFFFFFFFFu : 0xFF000000u;
                    lineComp[x] = newSilk ? silkCompRgb : maskCompRgb;
                }
            }
        };
        const int threadCount = qBound(1, QThread::idealThreadCount(), 16);
        if (threadCount <= 1 || h < 64) {
            runPatternBand(0, h);
        } else {
            const int rowsPerBand = (h + threadCount - 1) / threadCount;
            std::vector<std::thread> workers;
            workers.reserve(size_t(threadCount));
            for (int t = 0; t < threadCount; ++t) {
                const int y0 = t * rowsPerBand;
                const int y1 = qMin(h, y0 + rowsPerBand);
                if (y0 >= y1) break;
                workers.emplace_back(runPatternBand, y0, y1);
            }
            for (std::thread& worker : workers) if (worker.joinable()) worker.join();
        }
    }

    if (adaptiveJobs.empty()) return;

    std::vector<quint8> stampedMask(total, 0);

    for (const auto& job : adaptiveJobs) {
        const quint32 targetOwner = job.first;
        const MeshRuntime rt = prepareMeshRuntime(job.second);
        const double P = qMax(2.0, rt.pitch);
        const double span = qMax(1.0, rt.hi - rt.lo);
        const int step = qMax(1, int(std::round(P * 0.45)));
        const int gridW = (w + step - 1) / step;
        const int gridH = (h + step - 1) / step;
        const size_t gridCount = size_t(gridW) * size_t(gridH);

        std::vector<int> validCount(gridCount, 0);
        std::vector<double> sumF(gridCount, 0.0);
        std::vector<double> sumFX(gridCount, 0.0);
        std::vector<double> sumFY(gridCount, 0.0);
        std::vector<double> err(gridCount, 0.0);
        std::vector<float> placedX(gridCount, 0.0f);
        std::vector<float> placedY(gridCount, 0.0f);
        std::vector<float> placedR(gridCount, -1.0f);

        // 两趟分别处理：dotBaseSilk=0（原阻焊底 -> 丝印网点），dotBaseSilk=1（原丝印底 -> 阻焊网点）
        // 误差只在同底材、同归属区域的单元格间扩散，不跨边界产生光晕或溢出。
        for (int dotBaseSilk = 0; dotBaseSilk <= 1; ++dotBaseSilk) {
            std::fill(validCount.begin(), validCount.end(), 0);
            std::fill(sumF.begin(), sumF.end(), 0.0);
            std::fill(sumFX.begin(), sumFX.end(), 0.0);
            std::fill(sumFY.begin(), sumFY.end(), 0.0);
            std::fill(err.begin(), err.end(), 0.0);
            std::fill(placedR.begin(), placedR.end(), -1.0f);

            for (int y = 0; y < h; ++y) {
                const int gy = y / step;
                const size_t rowBase = size_t(y) * size_t(w);
                const size_t gRow = size_t(gy) * size_t(gridW);
                for (int x = 0; x < w; ++x) {
                    const size_t idx = rowBase + size_t(x);
                    if (hasOwners && ownersPtr[idx] != targetOwner) continue;
                    const quint8 fl = baseFlags[idx];
                    if (fl & 3u) continue; // 沉金/金属与裸露基材绝对不参与网点
                    if (((fl >> 2) & 1u) != quint8(dotBaseSilk)) continue;
                    const double tone = double(toneBuf[idx]);
                    if (tone < rt.lo) continue;
                    double exposure = qBound(0.0, (tone - rt.lo) / span + rt.bias, 1.0);
                    if (rt.polarity) exposure = 1.0 - exposure;
                    const double f = dotBaseSilk ? (1.0 - exposure) : exposure;
                    const size_t c = gRow + size_t(x / step);
                    ++validCount[c];
                    sumF[c] += f;
                    sumFX[c] += f * double(x);
                    sumFY[c] += f * double(y);
                }
            }

            const bool newSilk = (dotBaseSilk == 0);
            const QRgb newMaskRgb = newSilk ? silkMaskVal : 0xFF000000u;
            const QRgb newSilkRgb = newSilk ? 0xFFFFFFFFu : 0xFF000000u;
            const QRgb newCompRgb = newSilk ? silkCompRgb : maskCompRgb;

            for (int gy = 0; gy < gridH; ++gy) {
                const int dir = (gy & 1) ? -1 : 1;
                const int gxStart = (dir > 0) ? 0 : (gridW - 1);
                for (int gx = gxStart; gx >= 0 && gx < gridW; gx += dir) {
                    const size_t c = size_t(gy) * size_t(gridW) + size_t(gx);
                    if (validCount[c] <= 0) continue;

                    const double fEff = qBound(0.0, sumF[c] / double(validCount[c]), 1.0);
                    double owed = sumF[c] + err[c];

                    // 有机中心：按局部灰度质心定位，再叠加确定性蓝噪抖动打破规则网格感。
                    const double cellMinX = double(gx * step);
                    const double cellMaxX = double(qMin(w - 1, (gx + 1) * step - 1));
                    const double cellMinY = double(gy * step);
                    const double cellMaxY = double(qMin(h - 1, (gy + 1) * step - 1));
                    double px = (sumF[c] > 1e-4) ? (sumFX[c] / sumF[c]) : (0.5 * (cellMinX + cellMaxX));
                    double py = (sumF[c] > 1e-4) ? (sumFY[c] / sumF[c]) : (0.5 * (cellMinY + cellMaxY));
                    const double jx = (meshHash01(gx, gy, 11 + dotBaseSilk * 37) - 0.5) * double(step) * 0.9;
                    const double jy = (meshHash01(gx, gy, 23 + dotBaseSilk * 41) - 0.5) * double(step) * 0.9;
                    px = qBound(cellMinX, px + jx * rt.ca - jy * rt.sa, cellMaxX);
                    py = qBound(cellMinY, py + jx * rt.sa + jy * rt.ca, cellMaxY);

                    // 网点大小：同时受间距 P 与局部灰度 fEff 控制（间距越大点越大，灰度需求越高点越大且越密）。
                    double baseR = P * (0.14 + 0.34 * std::pow(fEff, 0.55));
                    if (rt.variation > 0) {
                        const double field = meshValueNoise(px / (P * 4.0), py / (P * 4.0), 7);
                        baseR *= 1.0 + (rt.variation / 100.0) * (field - 0.5) * 1.4;
                    }
                    const double r = qMax(0.55, baseR);
                    const double dotArea = (rt.shape == 0 || rt.shape == 2)
                        ? (3.14159265358979323846 * r * r)
                        : (4.0 * r * r);

                    // 蓝噪最小间距约束：中低密度保持清晰分离，高密度平滑放宽以无死角填满目标灰度。
                    bool tooClose = false;
                    if (fEff < 0.98) {
                        const double sep = (fEff < 0.65)
                            ? 0.88
                            : (0.88 - 0.45 * ((fEff - 0.65) / 0.35));
                        const int sr = qBound(2, int(std::ceil(2.0 * r / double(step))), 4);
                        const int ny0 = qMax(0, gy - sr), ny1 = qMin(gridH - 1, gy + sr);
                        const int nx0 = qMax(0, gx - sr), nx1 = qMin(gridW - 1, gx + sr);
                        for (int ny = ny0; ny <= ny1 && !tooClose; ++ny) {
                            const size_t nRow = size_t(ny) * size_t(gridW);
                            for (int nx = nx0; nx <= nx1; ++nx) {
                                const float orad = placedR[nRow + size_t(nx)];
                                if (orad <= 0.0f) continue;
                                const double ddx = px - double(placedX[nRow + size_t(nx)]);
                                const double ddy = py - double(placedY[nRow + size_t(nx)]);
                                const double minD = sep * (r + double(orad));
                                if (ddx * ddx + ddy * ddy < minD * minD) {
                                    tooClose = true;
                                    break;
                                }
                            }
                        }
                    }

                    if (!tooClose && owed >= 0.5 * dotArea && (fEff > 0.004 || owed >= dotArea)) {
                        const double rBound = (rt.shape == 2) ? (r * 1.35) : (rt.shape == 1 || rt.shape == 3 ? r * 1.42 : r);
                        const int x0 = qMax(0, int(std::floor(px - rBound)));
                        const int x1 = qMin(w - 1, int(std::ceil(px + rBound)));
                        const int y0 = qMax(0, int(std::floor(py - rBound)));
                        const int y1 = qMin(h - 1, int(std::ceil(py + rBound)));
                        const double seed = meshHash01(gx, gy, 31 + dotBaseSilk * 19) * 6.283185;
                        const double sqTheta = (rt.shape == 3) ? ((meshHash01(gx, gy, 43) - 0.5) * 0.9) : 0.0;
                        const double sc = std::cos(sqTheta), ss = std::sin(sqTheta);
                        const double sqN = (rt.shape == 3) ? (2.0 + meshHash01(gx, gy, 57) * 2.2) : 1e6;

                        int stamped = 0;
                        for (int qy = y0; qy <= y1; ++qy) {
                            const size_t qRowIdx = size_t(qy) * size_t(w);
                            QRgb *lineC = copperBits + qsizetype(qy) * copperBpl;
                            QRgb *lineM = maskBits + qsizetype(qy) * maskBpl;
                            QRgb *lineS = silkBits + qsizetype(qy) * silkBpl;
                            QRgb *lineComp = compBits + qsizetype(qy) * compBpl;
                            const double dy = double(qy) - py;
                            for (int qx = x0; qx <= x1; ++qx) {
                                const size_t qIdx = qRowIdx + size_t(qx);
                                if (stampedMask[qIdx]) continue;
                                if (hasOwners && ownersPtr[qIdx] != targetOwner) continue;
                                const quint8 qfl = baseFlags[qIdx];
                                if (qfl & 3u) continue; // 严禁影响沉金/金属或裸露基材
                                if (((qfl >> 2) & 1u) != quint8(dotBaseSilk)) continue;
                                if (double(toneBuf[qIdx]) < rt.lo) continue;

                                const double dx = double(qx) - px;
                                const double ldx = dx * rt.ca + dy * rt.sa;
                                const double ldy = -dx * rt.sa + dy * rt.ca;
                                bool hit = false;
                                if (rt.shape == 0 || rt.shape == 2) {
                                    double lr = r;
                                    if (rt.shape == 2) {
                                        const double ang = std::atan2(ldy, ldx);
                                        const double wobble = std::sin(ang * 3.0 + seed) * 0.16 + std::sin(ang * 5.0 + seed * 2.3) * 0.1;
                                        lr *= 1.0 + wobble * (0.6 + rt.variation / 200.0);
                                    }
                                    hit = (ldx * ldx + ldy * ldy <= lr * lr);
                                } else {
                                    const double sx = (rt.shape == 3) ? (ldx * sc + ldy * ss) : ldx;
                                    const double sy2 = (rt.shape == 3) ? (-ldx * ss + ldy * sc) : ldy;
                                    if (sqN > 100.0) {
                                        hit = (std::abs(sx) <= r && std::abs(sy2) <= r);
                                    } else {
                                        hit = (std::pow(std::abs(sx) / r, sqN) + std::pow(std::abs(sy2) / r, sqN) <= 1.0);
                                    }
                                }
                                if (!hit) continue;
                                stampedMask[qIdx] = 1;
                                ++stamped;
                                lineC[qx] = 0xFF000000u;
                                lineM[qx] = newMaskRgb;
                                lineS[qx] = newSilkRgb;
                                lineComp[qx] = newCompRgb;
                            }
                        }
                        if (stamped > 0) {
                            placedX[c] = float(px);
                            placedY[c] = float(py);
                            placedR[c] = float(r);
                            owed -= double(stamped);
                        }
                    }

                    owed = qBound(-1.5 * dotArea, owed, 1.5 * dotArea);
                    const int nCoords[4][2] = {
                        {gx + dir, gy},
                        {gx - dir, gy + 1},
                        {gx,       gy + 1},
                        {gx + dir, gy + 1}
                    };
                    const double nWeights[4] = {7.0, 3.0, 5.0, 1.0};
                    double wSum = 0.0;
                    for (int k = 0; k < 4; ++k) {
                        const int nx = nCoords[k][0], ny = nCoords[k][1];
                        if (nx >= 0 && nx < gridW && ny >= 0 && ny < gridH) {
                            if (validCount[size_t(ny) * size_t(gridW) + size_t(nx)] > 0) wSum += nWeights[k];
                        }
                    }
                    if (wSum > 0.0) {
                        const double invW = owed / wSum;
                        for (int k = 0; k < 4; ++k) {
                            const int nx = nCoords[k][0], ny = nCoords[k][1];
                            if (nx >= 0 && nx < gridW && ny >= 0 && ny < gridH) {
                                const size_t nc = size_t(ny) * size_t(gridW) + size_t(nx);
                                if (validCount[nc] > 0) err[nc] += invW * nWeights[k];
                            }
                        }
                    }
                }
            }
        }
    }
}
}


namespace {
ImageProcessor::RenderBackend s_renderBackend = ImageProcessor::RenderBackend::Auto;
QString s_activeRenderBackend = QStringLiteral("cpu");
}

void ImageProcessor::setRenderBackend(RenderBackend backend) { s_renderBackend = backend; }

ImageProcessor::RenderBackend ImageProcessor::renderBackend() { return s_renderBackend; }

QString ImageProcessor::activeRenderBackend() { return s_activeRenderBackend; }

QString ImageProcessor::gpuDeviceName() { return GpuRenderBackend::deviceName(); }

ImageProcessor::ImageProcessor() {
}

ImageProcessor::~ImageProcessor() {
}

QColor ImageProcessor::getSolderMaskColor(const QString& colorName) {
    // 阻焊颜色可自定义（Option -> 颜色设置），这里保留各自的默认 alpha（阻焊半透明合成语义）
    if (colorName == "蓝色") return QColor(s_customMaskBlue.red(),  s_customMaskBlue.green(),  s_customMaskBlue.blue(),  200);
    if (colorName == "红色") return QColor(s_customMaskRed.red(),   s_customMaskRed.green(),   s_customMaskRed.blue(),   200);
    if (colorName == "黑色") return QColor(s_customMaskBlack.red(), s_customMaskBlack.green(), s_customMaskBlack.blue(), 245);
    if (colorName == "绿色") return QColor(s_customMaskGreen.red(), s_customMaskGreen.green(), s_customMaskGreen.blue(), 200);
    if (colorName == "黄色") return QColor(s_customMaskYellow.red(), s_customMaskYellow.green(), s_customMaskYellow.blue(), 200);
    if (colorName == "紫色") return QColor(s_customMaskPurple.red(), s_customMaskPurple.green(), s_customMaskPurple.blue(), 200);
    return QColor(s_customMaskWhite.red(), s_customMaskWhite.green(), s_customMaskWhite.blue(), 220); // 白色
}

QColor ImageProcessor::getSilkColor(const QString& maskColorName) {
    // 白色阻焊板配黑色丝印（深灰，避免死黑）；其余颜色配白色丝印
    if (maskColorName == "白色") return QColor(20, 20, 20);
    return Qt::white;
}

// 自定义色值默认值：沉金 / OSP(#F0AA93) / 喷锡 / 裸露基材 + 阻焊层五色（RGB 与旧硬编码一致）
QColor ImageProcessor::s_customEnig = QColor(240, 217, 140);
QColor ImageProcessor::s_customOsp = QColor(240, 170, 147);
QColor ImageProcessor::s_customHasl = QColor(200, 200, 215);
QColor ImageProcessor::s_customBare = QColor(153, 187, 119);
QColor ImageProcessor::s_customMaskBlue  = QColor(0, 50, 150);
QColor ImageProcessor::s_customMaskBlack = QColor(10, 10, 10);
QColor ImageProcessor::s_customMaskRed   = QColor(150, 0, 0);
QColor ImageProcessor::s_customMaskGreen = QColor(0, 100, 50);
QColor ImageProcessor::s_customMaskWhite = QColor(240, 240, 240);
QColor ImageProcessor::s_customMaskYellow  = QColor(192, 167, 13);   // #C0A70D
QColor ImageProcessor::s_customMaskPurple = QColor(26, 0, 31);       // #1A001F

QColor ImageProcessor::getCustomEnigColor()          { return s_customEnig; }
QColor ImageProcessor::getCustomOspColor()           { return s_customOsp; }
QColor ImageProcessor::getCustomHaslColor()          { return s_customHasl; }
QColor ImageProcessor::getCustomBareSubstrateColor() { return s_customBare; }
QColor ImageProcessor::getCustomMaskBlueColor()      { return s_customMaskBlue; }
QColor ImageProcessor::getCustomMaskBlackColor()     { return s_customMaskBlack; }
QColor ImageProcessor::getCustomMaskRedColor()       { return s_customMaskRed; }
QColor ImageProcessor::getCustomMaskGreenColor()     { return s_customMaskGreen; }
QColor ImageProcessor::getCustomMaskWhiteColor()     { return s_customMaskWhite; }
QColor ImageProcessor::getCustomMaskYellowColor()    { return s_customMaskYellow; }
QColor ImageProcessor::getCustomMaskPurpleColor()    { return s_customMaskPurple; }
void ImageProcessor::setCustomEnigColor(const QColor& c)          { if (c.isValid()) s_customEnig = c; }
void ImageProcessor::setCustomOspColor(const QColor& c)           { if (c.isValid()) s_customOsp = c; }
void ImageProcessor::setCustomHaslColor(const QColor& c)          { if (c.isValid()) s_customHasl = c; }
void ImageProcessor::setCustomBareSubstrateColor(const QColor& c) { if (c.isValid()) s_customBare = c; }
void ImageProcessor::setCustomMaskBlueColor(const QColor& c)      { if (c.isValid()) s_customMaskBlue = c; }
void ImageProcessor::setCustomMaskBlackColor(const QColor& c)     { if (c.isValid()) s_customMaskBlack = c; }
void ImageProcessor::setCustomMaskRedColor(const QColor& c)       { if (c.isValid()) s_customMaskRed = c; }
void ImageProcessor::setCustomMaskGreenColor(const QColor& c)     { if (c.isValid()) s_customMaskGreen = c; }
void ImageProcessor::setCustomMaskWhiteColor(const QColor& c)     { if (c.isValid()) s_customMaskWhite = c; }
void ImageProcessor::setCustomMaskYellowColor(const QColor& c)    { if (c.isValid()) s_customMaskYellow = c; }
void ImageProcessor::setCustomMaskPurpleColor(const QColor& c)    { if (c.isValid()) s_customMaskPurple = c; }

QColor ImageProcessor::getMetalRenderColor(const QString& finishType) {
    if (finishType.contains("喷锡")) return getCustomHaslColor();
    if (finishType.contains("OSP")) return getCustomOspColor();
    return getCustomEnigColor();
}

QColor ImageProcessor::getBareSubstrateColor() {
    // 原先的基材颜色: QColor(QStringLiteral("#A07D40"));
    // 使用 HSL(60, 30%, 62%) 显示: QColor::fromHsl(60, 77, 158);
    // 现在改为 rgb(153, 187, 119)
    return getCustomBareSubstrateColor();
}

bool ImageProcessor::isMetal(
    const QColor& col,
    const QString& finishType,
    int goldThresh,
    int saturationThresh,
    int valueThresh) {

    // 金色/银色判定拖到 -1：该范围整片按金属处理 —— 阻焊全部开窗并铺铜；
    // 拖到最右侧（360）：该范围禁用金属判定（无金属），由区域参数逐像素生效。
    if (goldThresh < 0) return true;
    if (goldThresh >= Regions::NoMetalThreshold) return false;

    if (finishType.contains("喷锡")) {
        // 喷锡：检查是否为银色系
        bool isSilverHue = (col.saturation() < 40 || (col.hue() > 160 && col.hue() < 260));
        return isSilverHue && (col.value() > goldThresh);
    }

    if (finishType.contains("OSP")) {
        // OSP：色相接近自定义 OSP 色值（默认 #F0AA93，hue≈15°），逻辑与沉金一致
        const int ospHue = getCustomOspColor().hue();
        return (std::abs(col.hue() - ospHue) < 25 &&
                col.saturation() > saturationThresh &&
                col.value() > valueThresh);
    }

    // 沉金：检查色相是否接近金色
    return (std::abs(col.hue() - goldThresh) < 25 &&
            col.saturation() > saturationThresh &&
            col.value() > valueThresh);
}

bool ImageProcessor::isBaseCacheValid(
    const QImage& srcImage,
    int goldThresh,
    int silkThresh,
    int transThresh,
    int copperUnderMaskThresh,
    const QString& maskColorName,
    const QString& finishType,
    bool isWhiteMask,
    bool enableBareSubstrate,
    bool bareSubstrateUseGrayBinding,
    int bareSubstrateGrayMinPct,
    int bareSubstrateGrayMaxPct,
    int bareSubstrateColorSimilarityPct) const {

    return !srcImage.isNull()
        && srcImage.cacheKey() == m_cachedSourceKey
        && m_cachedMaskColor == getSolderMaskColor(maskColorName)
        && m_cachedMetalColor == getMetalRenderColor(finishType)
        && m_cachedBareColor == getBareSubstrateColor()
        && goldThresh == m_cachedGoldThresh
        && silkThresh == m_cachedSilkThresh
        && transThresh == m_cachedTransThresh
        && copperUnderMaskThresh == m_cachedCopperUnderMaskThresh
        && maskColorName == m_cachedMaskColorName
        && finishType == m_cachedFinishType
        && isWhiteMask == m_cachedIsWhiteMask
        && enableBareSubstrate == m_cachedEnableBareSubstrate
        && bareSubstrateUseGrayBinding == m_cachedBareSubstrateUseGrayBinding
        && bareSubstrateGrayMinPct == m_cachedBareSubstrateGrayMinPct
        && bareSubstrateGrayMaxPct == m_cachedBareSubstrateGrayMaxPct
        && bareSubstrateColorSimilarityPct == m_cachedBareSubstrateColorSimilarityPct;
}

void ImageProcessor::storeBaseCache(
    const QImage& srcImage,
    int goldThresh,
    int silkThresh,
    int transThresh,
    int copperUnderMaskThresh,
    const QString& maskColorName,
    const QString& finishType,
    bool isWhiteMask,
    bool enableBareSubstrate,
    bool bareSubstrateUseGrayBinding,
    int bareSubstrateGrayMinPct,
    int bareSubstrateGrayMaxPct,
    int bareSubstrateColorSimilarityPct,
    const QImage& outCopper,
    const QImage& outMask,
    const QImage& outSilk,
    const QImage& outBottom,
    const QImage& outCompositeBase) {

    m_cachedSourceKey = srcImage.cacheKey();
    m_cachedMaskColor = getSolderMaskColor(maskColorName);
    m_cachedMetalColor = getMetalRenderColor(finishType);
    m_cachedBareColor = getBareSubstrateColor();
    m_cachedGoldThresh = goldThresh;
    m_cachedSilkThresh = silkThresh;
    m_cachedTransThresh = transThresh;
    m_cachedCopperUnderMaskThresh = copperUnderMaskThresh;
    m_cachedMaskColorName = maskColorName;
    m_cachedFinishType = finishType;
    m_cachedIsWhiteMask = isWhiteMask;
    m_cachedEnableBareSubstrate = enableBareSubstrate;
    m_cachedBareSubstrateUseGrayBinding = bareSubstrateUseGrayBinding;
    m_cachedBareSubstrateGrayMinPct = bareSubstrateGrayMinPct;
    m_cachedBareSubstrateGrayMaxPct = bareSubstrateGrayMaxPct;
    m_cachedBareSubstrateColorSimilarityPct = bareSubstrateColorSimilarityPct;

    m_cachedCopper = outCopper;
    m_cachedMask = outMask;
    m_cachedSilk = outSilk;
    m_cachedBottom = outBottom;
    m_cachedCompositeBase = outCompositeBase;
}

void ImageProcessor::buildBaseLayers(
    const QImage& srcImage,
    int goldThresh,
    int silkThresh,
    int transThresh,
    int copperUnderMaskThresh,
    const QString& maskColorName,
    const QString& finishType,
    bool isWhiteMask,
    bool enableBareSubstrate,
    bool bareSubstrateUseGrayBinding,
    int bareSubstrateGrayMinPct,
    int bareSubstrateGrayMaxPct,
    int bareSubstrateColorSimilarityPct,
    QImage& outCopper,
    QImage& outMask,
    QImage& outSilk,
    QImage& outBottom,
    QImage& outCompositeBase,
    const Regions::RenderContext* regions,
    const Regions::Mesh* globalMesh) const {

    int w = srcImage.width();
    int h = srcImage.height();

    QColor maskColor = getSolderMaskColor(maskColorName);
    QColor silkColor = getSilkColor(maskColorName);
    QColor metalRenderColor = getMetalRenderColor(finishType);
    QColor bareSubstrateColor = getBareSubstrateColor();

    const int grayMinPct = qBound(0, qMin(bareSubstrateGrayMinPct, bareSubstrateGrayMaxPct), 100);
    const int grayMaxPct = qBound(0, qMax(bareSubstrateGrayMinPct, bareSubstrateGrayMaxPct), 100);
    const int similarityThreshold = qBound(0, bareSubstrateColorSimilarityPct, 100);

    // 敷铜阈值支持 -1（非金属非丝印区域全部触发）与 >=256（全部不触发），其余在 0..254 范围内渐变。
    const int effectiveCopperThresh = (copperUnderMaskThresh < 0) ? -1
        : ((copperUnderMaskThresh >= Regions::CopperDisableThreshold) ? Regions::CopperDisableThreshold
           : qBound(0, copperUnderMaskThresh, 254));

    // 合成颜色只取决于 5 个布尔判定（金属/基材/开窗/敷铜/丝印），共 32 种组合。
    // 预先算好查表，热循环里不再构造 QColor、不再做逐像素混色。
    QRgb compositeLut[32];
    {
        const QColor pixelBase(40, 35, 25);
        for (int idx = 0; idx < 32; ++idx) {
            const bool lutMetal = (idx & 16) != 0;
            const bool lutBare = (idx & 8) != 0;
            const bool lutMaskOpen = (idx & 4) != 0;
            const bool lutCopper = (idx & 2) != 0;
            const bool lutSilk = (idx & 1) != 0;
            QColor pixelRes = pixelBase;
            if (lutMetal) {
                pixelRes = metalRenderColor;
            } else if (lutBare) {
                pixelRes = bareSubstrateColor;
            } else {
                if (!lutMaskOpen) {
                    if (isWhiteMask) {
                        QColor appliedMask = lutCopper
                            ? blendColor(maskColor, QColor(200, 200, 210), 60)
                            : maskColor;
                        pixelRes = blendColor(pixelRes, appliedMask, 250);
                    } else {
                        QColor appliedMask = lutCopper ? maskColor.lighter(135) : maskColor;
                        pixelRes = blendColor(pixelRes, appliedMask, lutCopper ? 170 : 205);
                    }
                }
                if (lutSilk) {
                    pixelRes = silkColor;
                }
            }
            compositeLut[idx] = pixelRes.rgb();
        }
    }

    // 大图优先走 GPU 计算（小图调度开销大于收益，直接留在 CPU）。
    const bool gpuWanted = s_renderBackend != RenderBackend::Cpu;
    const bool gpuEligible = gpuWanted && qint64(w) * qint64(h) >= 200000
        && (srcImage.format() == QImage::Format_RGB32 || srcImage.format() == QImage::Format_ARGB32)
        && srcImage.bytesPerLine() == w * int(sizeof(QRgb));
    if (gpuEligible) {
        if (GpuRenderBackend::instance().render(w, h, srcImage.cacheKey(), reinterpret_cast<const QRgb *>(srcImage.constBits()), finishType,
                                                goldThresh, silkThresh, transThresh, effectiveCopperThresh,
                                                isWhiteMask, enableBareSubstrate, bareSubstrateUseGrayBinding,
                                                grayMinPct, grayMaxPct, similarityThreshold, compositeLut,
                                                regions, nullptr,
                                                outCopper, outMask, outSilk, outBottom, outCompositeBase)) {
            s_activeRenderBackend = QStringLiteral("gpu");
            applyHalftoneImpl(srcImage, isWhiteMask, silkThresh, compositeLut[(isWhiteMask ? 0 : 4) | 1], compositeLut[0],
                              regions, globalMesh, outCopper, outMask, outSilk, outCompositeBase);
            return;
        }
    }
    s_activeRenderBackend = QStringLiteral("cpu");

    outCopper = QImage(w, h, QImage::Format_RGB32);
    outMask = QImage(w, h, QImage::Format_RGB32);
    outSilk = QImage(w, h, QImage::Format_RGB32);
    outBottom = QImage(w, h, QImage::Format_RGB32);
    outCompositeBase = QImage(w, h, QImage::Format_RGB32);

    // 用原始字节指针 + 行跨度访问：行块并行时不能调用 QImage::scanLine（会触发 detach）。
    QRgb *copperBits = reinterpret_cast<QRgb *>(outCopper.bits());
    QRgb *maskBits = reinterpret_cast<QRgb *>(outMask.bits());
    QRgb *silkBits = reinterpret_cast<QRgb *>(outSilk.bits());
    QRgb *bottomBits = reinterpret_cast<QRgb *>(outBottom.bits());
    QRgb *compBits = reinterpret_cast<QRgb *>(outCompositeBase.bits());
    const QRgb *srcBits = reinterpret_cast<const QRgb *>(srcImage.constBits());
    const qsizetype copperBpl = outCopper.bytesPerLine() / qsizetype(sizeof(QRgb));
    const qsizetype maskBpl = outMask.bytesPerLine() / qsizetype(sizeof(QRgb));
    const qsizetype silkBpl = outSilk.bytesPerLine() / qsizetype(sizeof(QRgb));
    const qsizetype bottomBpl = outBottom.bytesPerLine() / qsizetype(sizeof(QRgb));
    const qsizetype compBpl = outCompositeBase.bytesPerLine() / qsizetype(sizeof(QRgb));
    const qsizetype srcBpl = srcImage.bytesPerLine() / qsizetype(sizeof(QRgb));

    const Regions::RenderContext *regionCtx = regions;
    const auto renderBand = [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            QRgb *lineCopper = copperBits + qsizetype(y) * copperBpl;
            QRgb *lineMask = maskBits + qsizetype(y) * maskBpl;
            QRgb *lineSilk = silkBits + qsizetype(y) * silkBpl;
            QRgb *lineBottom = bottomBits + qsizetype(y) * bottomBpl;
            QRgb *lineComp = compBits + qsizetype(y) * compBpl;
            const QRgb *lineSrc = srcBits + qsizetype(y) * srcBpl;

            quint32 previousOwner = std::numeric_limits<quint32>::max();
            const Regions::Parameters *local = nullptr;

            for (int x = 0; x < w; ++x) {
                if (regionCtx) {
                    const quint32 owner = regionCtx->owners[y * w + x];
                    if (owner != previousOwner) {
                        previousOwner = owner;
                        auto it = regionCtx->parameters.constFind(owner);
                        local = it == regionCtx->parameters.constEnd() ? nullptr : &it.value();
                    }
                }
                const int pixelGold = local ? (*local)[Regions::Gold] : goldThresh;
                const int pixelSilk = local ? (*local)[Regions::Silk] : silkThresh;
                const int pixelTrans = local ? (*local)[Regions::Trans] : transThresh;
                const int rawCopper = local ? (*local)[Regions::Copper] : effectiveCopperThresh;
                const int pixelCopper = (rawCopper < 0) ? -1
                    : ((rawCopper >= Regions::CopperDisableThreshold) ? Regions::CopperDisableThreshold
                       : qBound(0, rawCopper, 254));
                const int pixelBareMin = local ? qMin((*local)[Regions::BareMin], (*local)[Regions::BareMax]) : grayMinPct;
                const int pixelBareMax = local ? qMax((*local)[Regions::BareMin], (*local)[Regions::BareMax]) : grayMaxPct;
                const int pixelSimilarity = local ? (*local)[Regions::BareSimilarity] : similarityThreshold;
                const QRgb pixel = lineSrc[x];
                // qGray 的等价整数写法，避免每像素函数调用。
                const int gray = (qRed(pixel) * 11 + qGreen(pixel) * 16 + qBlue(pixel) * 5) >> 5;

                const bool isMetalPixel = isMetal(QColor(pixel), finishType, pixelGold);
                // 丝印判定：-1 表示非金属区全部触发，>=256 表示全部不触发；
                // 深色阻焊 = 源图亮像素（白墨印深色板）；白色阻焊 = 源图暗像素（黑墨印白板）。
                bool silk = false;
                if (!isMetalPixel) {
                    if (pixelSilk < 0) {
                        silk = true;
                    } else if (pixelSilk < Regions::SilkDisableThreshold) {
                        silk = isWhiteMask ? (gray < (255 - pixelSilk)) : (gray > pixelSilk);
                    }
                }
                // 敷铜判定：-1 表示非金属非丝印区全部触发，>=256 表示全部不触发；
                // 深色阻焊 = 灰度较亮处；白色阻焊相反 = 灰度较深处。
                bool copperUnderMask = false;
                if (!isMetalPixel && !silk) {
                    if (pixelCopper < 0) {
                        copperUnderMask = true;
                    } else if (pixelCopper < Regions::CopperDisableThreshold) {
                        copperUnderMask = isWhiteMask ? (gray < pixelCopper) : (gray > pixelCopper);
                    }
                }
                bool bareSubstratePixel = false;

                if (enableBareSubstrate && !isMetalPixel) {
                    if (bareSubstrateUseGrayBinding) {
                        const int grayPct = (gray * 200 + 255) / 510;
                        bareSubstratePixel = (grayPct >= pixelBareMin && grayPct <= pixelBareMax);
                    } else {
                        bareSubstratePixel = (colorSimilarityPercent(QColor(pixel), bareSubstrateColor) >= pixelSimilarity);
                    }
                }

                // 如果该像素被判定为裸露基材，则该处不应被视为敷铜（阻断铜层输出）
                if (bareSubstratePixel) {
                    copperUnderMask = false;
                }

                // 裸露基材同时作用于丝印层剔除和阻焊开窗：启用裸露基材时，相应位置应当被视为阻焊开窗（即不覆盖阻焊）。
                const bool bottomOpen = (gray > pixelTrans);
                const bool maskOpen = isMetalPixel || (silk && !isWhiteMask) || bareSubstratePixel;

                lineCopper[x] = (isMetalPixel || copperUnderMask) ? 0xFFFFFFFF : 0xFF000000;
                lineMask[x] = maskOpen ? 0xFFFFFFFF : 0xFF000000;
                lineSilk[x] = (silk && !bareSubstratePixel) ? 0xFFFFFFFF : 0xFF000000;
                lineBottom[x] = bottomOpen ? 0xFFFFFFFF : 0xFF000000;
                const int lutIndex = (isMetalPixel ? 16 : 0) | (bareSubstratePixel ? 8 : 0)
                    | (maskOpen ? 4 : 0) | (copperUnderMask ? 2 : 0) | (silk ? 1 : 0);
                lineComp[x] = compositeLut[lutIndex];
            }
        }
    };

    const int ideal = QThread::idealThreadCount();
    const int threadCount = qBound(1, ideal, 16);
    const int rowsPerBand = (h + threadCount - 1) / threadCount;
    if (threadCount <= 1 || h < 64) {
        renderBand(0, h);
    } else {
        std::vector<std::thread> workers;
        workers.reserve(size_t(threadCount));
        for (int t = 0; t < threadCount; ++t) {
            const int y0 = t * rowsPerBand;
            const int y1 = qMin(h, y0 + rowsPerBand);
            if (y0 >= y1) break;
            workers.emplace_back(renderBand, y0, y1);
        }
        for (std::thread &worker : workers) {
            if (worker.joinable()) worker.join();
        }
    }

    applyHalftoneImpl(srcImage, isWhiteMask, silkThresh, compositeLut[(isWhiteMask ? 0 : 4) | 1], compositeLut[0],
                      regions, globalMesh, outCopper, outMask, outSilk, outCompositeBase);
}

void ImageProcessor::applyHalftone(
    const QImage& srcImage,
    const QString& maskColorName,
    bool isWhiteMask,
    int silkThresh,
    const Regions::RenderContext* regions,
    const Regions::Mesh* globalMesh,
    QImage& outCopper,
    QImage& outMask,
    QImage& outSilk,
    QImage& outComposite) const {
    const QColor pixelBase(40, 35, 25);
    const QColor maskColor = getSolderMaskColor(maskColorName);
    const QRgb silkCompRgb = getSilkColor(maskColorName).rgb();
    const QRgb maskCompRgb = isWhiteMask
        ? blendColor(pixelBase, maskColor, 250).rgb()
        : blendColor(pixelBase, maskColor, 205).rgb();
    applyHalftoneImpl(srcImage, isWhiteMask, silkThresh, silkCompRgb, maskCompRgb,
                      regions, globalMesh, outCopper, outMask, outSilk, outComposite);
}

void ImageProcessor::renderLEDOverlay(
    QImage& composite,
    const QImage& bottomMask,
    const QVector<LEDStrip>& ledStrips,
    int ledRadVal) const {

    if (composite.isNull() || bottomMask.isNull() || ledStrips.isEmpty() || ledRadVal <= 0) {
        return;
    }

    int w = composite.width();
    int h = composite.height();

    for (int y = 0; y < h; ++y) {
        QRgb *lineComp = (QRgb *)composite.scanLine(y);
        const QRgb *lineBottom = (const QRgb *)bottomMask.constScanLine(y);

        for (int x = 0; x < w; ++x) {
            if (qGray(lineBottom[x]) < 128) {
                continue;
            }

            int rAcc = 0, gAcc = 0, bAcc = 0;

            for (const auto& s : ledStrips) {
                if (std::abs(x - s.end.x()) > ledRadVal && std::abs(x - s.start.x()) > ledRadVal)
                    continue;

                float d = 0;
                float l2 = std::pow(s.start.x() - s.end.x(), 2) + std::pow(s.start.y() - s.end.y(), 2);
                if (l2 == 0.0) {
                    d = std::sqrt(std::pow(x - s.end.x(), 2) + std::pow(y - s.end.y(), 2));
                } else {
                    float t = std::max(0.0f, std::min(1.0f,
                        (float)((x - s.start.x()) * (s.end.x() - s.start.x()) +
                               (y - s.start.y()) * (s.end.y() - s.start.y())) / l2));
                    QPoint proj(s.start.x() + t * (s.end.x() - s.start.x()),
                                s.start.y() + t * (s.end.y() - s.start.y()));
                    d = std::sqrt(std::pow(x - proj.x(), 2) + std::pow(y - proj.y(), 2));
                }

                if (d < ledRadVal) {
                    float factor = std::pow(1.0f - (d / ledRadVal), 1.8f);
                    rAcc += s.color.red() * factor;
                    gAcc += s.color.green() * factor;
                    bAcc += s.color.blue() * factor;
                }
            }

            if (rAcc + gAcc + bAcc > 10) {
                lineComp[x] = QColor(qMin(255, rAcc), qMin(255, gAcc), qMin(255, bAcc)).rgb();
            }
        }
    }
}

void ImageProcessor::processImage(
    const QImage& srcImage,
    int goldThresh,
    int silkThresh,
    int transThresh,
    int copperUnderMaskThresh,
    int ledRadVal,
    const QString& maskColorName,
    const QString& finishType,
    bool isWhiteMask,
    bool enableBareSubstrate,
    bool bareSubstrateUseGrayBinding,
    int bareSubstrateGrayMinPct,
    int bareSubstrateGrayMaxPct,
    int bareSubstrateColorSimilarityPct,
    QImage& outCopper,
    QImage& outMask,
    QImage& outSilk,
    QImage& outBottom,
    QImage& outComposite,
    const QVector<LEDStrip>& ledStrips,
    bool renderLEDs,
    const Regions::RenderContext* regions,
    const Regions::Mesh* globalMesh,
    bool applyMesh) {
    if (srcImage.isNull()) {
        outCopper = QImage();
        outMask = QImage();
        outSilk = QImage();
        outBottom = QImage();
        outComposite = QImage();
        return;
    }

    Regions::RenderContext baseRegionContext;
    const Regions::RenderContext* effectiveRegions = regions;
    const Regions::Mesh* effectiveGlobalMesh = applyMesh ? globalMesh : nullptr;
    if (!applyMesh && regions && !regions->meshes.isEmpty()) {
        baseRegionContext.owners = regions->owners;
        baseRegionContext.parameters = regions->parameters;
        baseRegionContext.edges = regions->edges;
        baseRegionContext.revision = regions->revision;
        effectiveRegions = &baseRegionContext;
    }

    const quint64 regionRevision = effectiveRegions ? effectiveRegions->revision : 0;
    // 网点签名：把全局网点与所有区域网点参数压进缓存键；延迟网点时不计入基础层缓存键。
    quint64 meshSignature = 1469598103934665603ull;
    auto foldMesh = [&meshSignature](const Regions::Mesh& m) {
        const quint64 values[] = { quint64(m.enabled), quint64(m.shape), quint64(m.arrangement),
            quint64(m.pitch), quint64(m.angle), quint64(m.jitter + 100), quint64(m.grayMin),
            quint64(m.grayMax), quint64(m.polarity), quint64(m.variation) };
        for (quint64 v : values) meshSignature = (meshSignature ^ v) * 1099511628211ull;
    };
    if (effectiveGlobalMesh) foldMesh(*effectiveGlobalMesh); else meshSignature = meshSignature * 1099511628211ull;
    // 渲染后端也计入缓存键：切换 CPU/GPU 必须重算基础层。
    meshSignature = (meshSignature ^ quint64(s_renderBackend)) * 1099511628211ull;
    if (applyMesh && effectiveRegions) {
        for (auto it = effectiveRegions->meshes.constBegin(); it != effectiveRegions->meshes.constEnd(); ++it) {
            meshSignature = (meshSignature ^ it.key()) * 1099511628211ull;
            foldMesh(it.value());
        }
    }
    if (m_cachedRegionRevision != regionRevision || m_cachedMeshSignature != meshSignature || !isBaseCacheValid(srcImage, goldThresh, silkThresh, transThresh, copperUnderMaskThresh, maskColorName, finishType, isWhiteMask,
                          enableBareSubstrate, bareSubstrateUseGrayBinding, bareSubstrateGrayMinPct, bareSubstrateGrayMaxPct, bareSubstrateColorSimilarityPct)) {
        buildBaseLayers(
            srcImage,
            goldThresh,
            silkThresh,
            transThresh,
            copperUnderMaskThresh,
            maskColorName,
            finishType,
            isWhiteMask,
            enableBareSubstrate,
            bareSubstrateUseGrayBinding,
            bareSubstrateGrayMinPct,
            bareSubstrateGrayMaxPct,
            bareSubstrateColorSimilarityPct,
            outCopper,
            outMask,
            outSilk,
            outBottom,
            outComposite,
            effectiveRegions,
            effectiveGlobalMesh);

        m_cachedRegionRevision = regionRevision;
        m_cachedMeshSignature = meshSignature;
        storeBaseCache(
            srcImage,
            goldThresh,
            silkThresh,
            transThresh,
            copperUnderMaskThresh,
            maskColorName,
            finishType,
            isWhiteMask,
            enableBareSubstrate,
            bareSubstrateUseGrayBinding,
            bareSubstrateGrayMinPct,
            bareSubstrateGrayMaxPct,
            bareSubstrateColorSimilarityPct,
            outCopper,
            outMask,
            outSilk,
            outBottom,
            outComposite);
    } else {
        outCopper = m_cachedCopper;
        outMask = m_cachedMask;
        outSilk = m_cachedSilk;
        outBottom = m_cachedBottom;
        outComposite = m_cachedCompositeBase;
    }

    if (renderLEDs) {
        renderLEDOverlay(outComposite, outBottom, ledStrips, ledRadVal);
    }
}
