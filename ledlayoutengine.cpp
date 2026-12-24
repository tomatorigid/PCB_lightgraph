#include "ledlayoutengine.h"
#include <cmath>
#include <algorithm>
#include <QPainter>
#include <QDebug>

namespace {
static float cross2d(const QPointF& a, const QPointF& b, const QPointF& c) {
    return float((b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x()));
}

static bool onSegment(const QPointF& a, const QPointF& b, const QPointF& p) {
    return p.x() >= qMin(a.x(), b.x()) && p.x() <= qMax(a.x(), b.x())
        && p.y() >= qMin(a.y(), b.y()) && p.y() <= qMax(a.y(), b.y());
}

static bool segmentsIntersect(const QPointF& a1, const QPointF& a2, const QPointF& b1, const QPointF& b2) {
    const float d1 = cross2d(a1, a2, b1);
    const float d2 = cross2d(a1, a2, b2);
    const float d3 = cross2d(b1, b2, a1);
    const float d4 = cross2d(b1, b2, a2);

    if (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) &&
        ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))) {
        return true;
    }

    const float eps = 1e-5f;
    if (std::abs(d1) <= eps && onSegment(a1, a2, b1)) return true;
    if (std::abs(d2) <= eps && onSegment(a1, a2, b2)) return true;
    if (std::abs(d3) <= eps && onSegment(b1, b2, a1)) return true;
    if (std::abs(d4) <= eps && onSegment(b1, b2, a2)) return true;
    return false;
}

static float segmentToSegmentDistance(const QPointF& a1, const QPointF& a2, const QPointF& b1, const QPointF& b2) {
    if (segmentsIntersect(a1, a2, b1, b2)) return 0.0f;
    const float d1 = LEDLayoutEngine::distanceToSegmentF(float(a1.x()), float(a1.y()), float(b1.x()), float(b1.y()), float(b2.x()), float(b2.y()));
    const float d2 = LEDLayoutEngine::distanceToSegmentF(float(a2.x()), float(a2.y()), float(b1.x()), float(b1.y()), float(b2.x()), float(b2.y()));
    const float d3 = LEDLayoutEngine::distanceToSegmentF(float(b1.x()), float(b1.y()), float(a1.x()), float(a1.y()), float(a2.x()), float(a2.y()));
    const float d4 = LEDLayoutEngine::distanceToSegmentF(float(b2.x()), float(b2.y()), float(a1.x()), float(a1.y()), float(a2.x()), float(a2.y()));
    return std::min(std::min(d1, d2), std::min(d3, d4));
}

static bool pointInNormalizedPolygon(const QVector<QPointF>& poly, double nx, double ny) {
    bool inside = false;
    for (int i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const double xi = poly[i].x(), yi = poly[i].y();
        const double xj = poly[j].x(), yj = poly[j].y();
        if (((yi > ny) != (yj > ny)) && (nx < (xj - xi) * (ny - yi) / (yj - yi) + xi))
            inside = !inside;
    }
    return inside;
}

static bool pointInsideSafeBoard(const BoardShapeConfig& cfg, double x, double y, int w, int h, double marginPx) {
    if (x < marginPx || x > double(w - 1) - marginPx || y < marginPx || y > double(h - 1) - marginPx) {
        return false;
    }
    if (!cfg.isActive()) return true;
    const double shortSide = double(qMin(w, h));
    if (cfg.hasCustomOutline()) {
        // 自定义异形板框优先于圆角矩形：按归一化多边形判定内外，并保证离板边至少 marginPx。
        if (!pointInNormalizedPolygon(cfg.customOutlineNorm, x / double(w), y / double(h)))
            return false;
        for (int i = 0; i < cfg.customOutlineNorm.size(); ++i) {
            const QPointF& a = cfg.customOutlineNorm[i];
            const QPointF& b = cfg.customOutlineNorm[(i + 1) % cfg.customOutlineNorm.size()];
            const float ax = float(a.x() * w), ay = float(a.y() * h);
            const float bx = float(b.x() * w), by = float(b.y() * h);
            if (LEDLayoutEngine::distanceToSegmentF(float(x), float(y), ax, ay, bx, by) < float(marginPx))
                return false;
        }
    } else {
    const double cornerR = (qBound(0, cfg.cornerRadiusPct, 50) / 100.0) * shortSide;
    if (cornerR > 0.5) {
        const double sdf = BoardShape::roundedRectSdf(x, y, double(w), double(h), cornerR);
        if (sdf > -marginPx) return false;
    }
    }
    if (cfg.holeEnabled) {
        const BoardShape::PixelGeometry geom = BoardShape::resolvePixelGeometry(cfg, QSize(w, h), false);
        const double exclR = qMax(geom.holeRadius, geom.ringOuterRadius) + marginPx;
        if (BoardShape::holeCenterDist(geom, x + geom.padLeft, y + geom.padTop) < exclR) return false;
    }
    return true;
}

static QColor normalizeLedFilamentColor(double avgR, double avgG, double avgB) {
    QColor c(qBound(0, int(std::round(avgR)), 255),
             qBound(0, int(std::round(avgG)), 255),
             qBound(0, int(std::round(avgB)), 255));
    int h = 0, s = 0, v = 0;
    c.getHsv(&h, &s, &v);
    if (s < 28) {
        // 中性/白色区域默认暖金白光 LED，使点亮前后在白丝印上也有清晰可辨的透光暖感
        return QColor(255, 224, 158);
    }
    // 适度提亮与保色，使细灯条颜色接近真实发光 LED
    const int boostedS = qBound(85, int(std::round(s * 1.12)), 245);
    const int boostedV = qBound(228, v, 255);
    return QColor::fromHsv(h, boostedS, boostedV);
}
} // namespace

LEDLayoutEngine::LEDLayoutEngine() = default;
LEDLayoutEngine::~LEDLayoutEngine() = default;

float LEDLayoutEngine::distanceToSegmentF(float px, float py, float vx, float vy, float wx, float wy) {
    const float dx = wx - vx;
    const float dy = wy - vy;
    const float l2 = dx * dx + dy * dy;
    if (l2 <= 1e-6f) {
        const float ex = px - vx;
        const float ey = py - vy;
        return std::sqrt(ex * ex + ey * ey);
    }
    const float t = qBound(0.0f, ((px - vx) * dx + (py - vy) * dy) / l2, 1.0f);
    const float projX = vx + t * dx;
    const float projY = vy + t * dy;
    const float ex = px - projX;
    const float ey = py - projY;
    return std::sqrt(ex * ex + ey * ey);
}

float LEDLayoutEngine::distanceToSegment(QPoint p, QPoint v, QPoint w) {
    return distanceToSegmentF(float(p.x()), float(p.y()), float(v.x()), float(v.y()), float(w.x()), float(w.y()));
}

float LEDLayoutEngine::computeBacklightAttenuation(float distancePx, float radiusPx) {
    if (radiusPx <= 0.0f || distancePx >= radiusPx) return 0.0f;
    if (distancePx <= 0.0f) return 1.0f;
    // 线性范围衰减：灯条中心处强度为 1.0，随距离线性递减至半径边界处 0.0，
    // 让「灯光半径」与「中心强度」滑杆的变化效果直观均匀、边界利落
    return qBound(0.0f, 1.0f - (distancePx / radiusPx), 1.0f);
}

QVector<LEDStrip> LEDLayoutEngine::autoSuggestLEDs(
    const QImage& srcImage,
    int targetCount,
    int ledRadius)
{
    return autoSuggestLEDs(srcImage, QImage(), QImage(), targetCount, ledRadius, BoardShapeConfig());
}

QVector<LEDStrip> LEDLayoutEngine::autoSuggestLEDs(
    const QImage& srcImage,
    const QImage& bottomMask,
    const QImage& copperMask,
    int targetCount,
    int ledRadius,
    const BoardShapeConfig& boardShape)
{
    QVector<LEDStrip> result;
    if (srcImage.isNull() || targetCount <= 0) return result;

    const int w = srcImage.width();
    const int h = srcImage.height();
    if (w <= 2 || h <= 2) return result;

    // 统一像素格式：非 32 位输入先转 RGB32，避免按 QRgb 步长越界读。
    const QImage src = (srcImage.format() == QImage::Format_RGB32 || srcImage.format() == QImage::Format_ARGB32)
        ? srcImage : srcImage.convertToFormat(QImage::Format_RGB32);
    const BoardShape::PixelGeometry maskGeom = BoardShape::resolvePixelGeometry(boardShape, QSize(w, h), false);
    const bool bottomDirect = !bottomMask.isNull() && bottomMask.size() == srcImage.size();
    const bool bottomPadded = !bottomDirect && !bottomMask.isNull()
        && bottomMask.width() == maskGeom.width && bottomMask.height() == maskGeom.height;
    const bool copperDirect = !copperMask.isNull() && copperMask.size() == srcImage.size();
    const bool copperPadded = !copperDirect && !copperMask.isNull()
        && copperMask.width() == maskGeom.width && copperMask.height() == maskGeom.height;
    // 主线支持与扩展后画布同尺寸的带留边遮罩（外置挂耳）；其余尺寸不匹配的旧遮罩
    // （如渐进预览缓存）重采样回源图坐标，同时统一转成 32 位格式避免按 QRgb 步长错位读。
    auto normalizeMask = [&](const QImage& mask, bool direct, bool padded) {
        if (mask.isNull()) return QImage();
        QImage out = mask;
        if (!direct && !padded)
            out = out.scaled(src.size(), Qt::IgnoreAspectRatio, Qt::FastTransformation);
        if (out.format() != QImage::Format_RGB32 && out.format() != QImage::Format_ARGB32)
            out = out.convertToFormat(QImage::Format_RGB32);
        return out;
    };
    const QImage bottomFull = normalizeMask(bottomMask, bottomDirect, bottomPadded);
    const QImage copperFull = normalizeMask(copperMask, copperDirect, copperPadded);
    const bool hasBottom = !bottomFull.isNull();
    const bool hasCopper = !copperFull.isNull();

    const int kCount = qBound(1, targetCount, 12);
    const double shortSide = double(qMin(w, h));
    const double edgeMargin = qMax(4.0, shortSide * 0.032);

    // 1. 下采样构建透光权重样本网格（最长边 <= 200，保证毫秒级响应且完全确定性）
    const int maxGrid = 200;
    const int longSide = qMax(w, h);
    const int step = qMax(1, int(std::ceil(double(longSide) / double(maxGrid))));
    const int gw = (w + step - 1) / step;
    const int gh = (h + step - 1) / step;

    struct Sample {
        float x = 0.0f;
        float y = 0.0f;
        float weight = 0.0f;
        float r = 255.0f;
        float g = 248.0f;
        float b = 230.0f;
        int cluster = -1;
    };

    QVector<float> gridWeights(gw * gh, 0.0f);
    QVector<Sample> samples;
    samples.reserve((gw * gh) / 3);

    auto collectSamples = [&](bool requireTransmissive) {
        samples.clear();
        std::fill(gridWeights.begin(), gridWeights.end(), 0.0f);
        for (int gy = 0; gy < gh; ++gy) {
            const int sy = qMin(h - 1, gy * step + step / 2);
            const QRgb* sRow = reinterpret_cast<const QRgb*>(src.constScanLine(sy));
            const int bRowY = sy + (bottomPadded ? maskGeom.padTop : 0);
            const int cRowY = sy + (copperPadded ? maskGeom.padTop : 0);
            const QRgb* bRow = (hasBottom && bRowY >= 0 && bRowY < bottomFull.height())
                ? reinterpret_cast<const QRgb*>(bottomFull.constScanLine(bRowY)) : nullptr;
            const QRgb* cRow = (hasCopper && cRowY >= 0 && cRowY < copperFull.height())
                ? reinterpret_cast<const QRgb*>(copperFull.constScanLine(cRowY)) : nullptr;
            for (int gx = 0; gx < gw; ++gx) {
                const int sx = qMin(w - 1, gx * step + step / 2);
                if (!pointInsideSafeBoard(boardShape, double(sx), double(sy), w, h, edgeMargin)) continue;

                const int bx = sx + (bottomPadded ? maskGeom.padLeft : 0);
                const int cx = sx + (copperPadded ? maskGeom.padLeft : 0);
                const bool bottomOpen = !bRow || ((bRow[qBound(0, bx, bottomFull.width() - 1)] & 0xFFu) > 128u);
                const bool copperFree = !cRow || ((cRow[qBound(0, cx, copperFull.width() - 1)] & 0xFFu) <= 128u);
                if (requireTransmissive && !(bottomOpen && copperFree)) continue;

                const QColor c = QColor::fromRgb(sRow[sx]);
                const int val = c.value();
                if (!requireTransmissive && val < 70) continue;

                const float lum = float(val) / 255.0f;
                const float sat = float(c.saturation()) / 255.0f;
                const float wt = (0.40f + 0.60f * lum) * (1.0f + 0.30f * sat);
                gridWeights[gy * gw + gx] = wt;

                Sample sp;
                sp.x = float(sx);
                sp.y = float(sy);
                sp.weight = wt;
                sp.r = float(c.red());
                sp.g = float(c.green());
                sp.b = float(c.blue());
                samples.append(sp);
            }
        }
    };

    collectSamples(hasBottom || hasCopper);
    if (samples.size() < 6) {
        // 若透光开窗极少，则回退到板内亮区保证仍能合理给出参考灯条
        collectSamples(false);
    }
    if (samples.isEmpty()) return result;

    // 2. 确定性最远点加权初始化（优先落在高密度透光块中心）
    QVector<QPointF> centers;
    centers.reserve(kCount);

    int firstIdx = 0;
    float bestDensity = -1.0f;
    for (int i = 0; i < samples.size(); ++i) {
        const int gx = qBound(0, int(samples[i].x) / step, gw - 1);
        const int gy = qBound(0, int(samples[i].y) / step, gh - 1);
        float localSum = 0.0f;
        for (int dy = -2; dy <= 2; ++dy) {
            const int yy = gy + dy;
            if (yy < 0 || yy >= gh) continue;
            for (int dx = -2; dx <= 2; ++dx) {
                const int xx = gx + dx;
                if (xx < 0 || xx >= gw) continue;
                localSum += gridWeights[yy * gw + xx];
            }
        }
        if (localSum > bestDensity) {
            bestDensity = localSum;
            firstIdx = i;
        }
    }
    centers.append(QPointF(samples[firstIdx].x, samples[firstIdx].y));

    const double minSeedDist = qMax(14.0, shortSide * 0.09);
    for (int k = 1; k < kCount; ++k) {
        int bestIdx = -1;
        double bestScore = -1.0;
        for (int i = 0; i < samples.size(); ++i) {
            double minD2 = 1e30;
            for (const QPointF& c : centers) {
                const double dx = double(samples[i].x) - c.x();
                const double dy = double(samples[i].y) - c.y();
                const double d2 = dx * dx + dy * dy;
                if (d2 < minD2) minD2 = d2;
            }
            if (minD2 < minSeedDist * minSeedDist) continue;
            const double score = minD2 * double(samples[i].weight);
            if (score > bestScore) {
                bestScore = score;
                bestIdx = i;
            }
        }
        if (bestIdx < 0) break;
        centers.append(QPointF(samples[bestIdx].x, samples[bestIdx].y));
    }

    const int actualK = centers.size();
    if (actualK <= 0) return result;

    // 3. 加权 K-Means 迭代细化，使灯条均匀覆盖各个主要透光区
    for (int iter = 0; iter < 8; ++iter) {
        QVector<double> sumX(actualK, 0.0), sumY(actualK, 0.0), sumW(actualK, 0.0);
        for (Sample& sp : samples) {
            int bestC = 0;
            double bestD2 = 1e30;
            for (int c = 0; c < actualK; ++c) {
                const double dx = double(sp.x) - centers[c].x();
                const double dy = double(sp.y) - centers[c].y();
                const double d2 = dx * dx + dy * dy;
                if (d2 < bestD2) {
                    bestD2 = d2;
                    bestC = c;
                }
            }
            sp.cluster = bestC;
            sumX[bestC] += double(sp.x) * double(sp.weight);
            sumY[bestC] += double(sp.y) * double(sp.weight);
            sumW[bestC] += double(sp.weight);
        }
        for (int c = 0; c < actualK; ++c) {
            if (sumW[c] > 1e-6) {
                centers[c] = QPointF(sumX[c] / sumW[c], sumY[c] / sumW[c]);
            }
        }
    }

    // 4. 逐簇计算 2D PCA 主轴方向，拟合细长贴片灯条并采样高饱和发光色
    struct ClusterStats {
        int id = 0;
        double totalW = 0.0;
        int count = 0;
        double cx = 0.0, cy = 0.0;
        double cxx = 0.0, cxy = 0.0, cyy = 0.0;
        double sumR = 0.0, sumG = 0.0, sumB = 0.0, colorW = 0.0;
    };

    QVector<ClusterStats> stats(actualK);
    for (int c = 0; c < actualK; ++c) stats[c].id = c;

    for (const Sample& sp : samples) {
        if (sp.cluster < 0 || sp.cluster >= actualK) continue;
        ClusterStats& st = stats[sp.cluster];
        const double wt = double(sp.weight);
        st.totalW += wt;
        st.count += 1;
        st.cx += double(sp.x) * wt;
        st.cy += double(sp.y) * wt;
        const double cw = wt * (0.4 + 0.6 * (std::max({sp.r, sp.g, sp.b}) / 255.0));
        st.sumR += double(sp.r) * cw;
        st.sumG += double(sp.g) * cw;
        st.sumB += double(sp.b) * cw;
        st.colorW += cw;
    }
    for (ClusterStats& st : stats) {
        if (st.totalW > 1e-6) {
            st.cx /= st.totalW;
            st.cy /= st.totalW;
        }
    }
    for (const Sample& sp : samples) {
        if (sp.cluster < 0 || sp.cluster >= actualK) continue;
        ClusterStats& st = stats[sp.cluster];
        const double dx = double(sp.x) - st.cx;
        const double dy = double(sp.y) - st.cy;
        const double wt = double(sp.weight);
        st.cxx += wt * dx * dx;
        st.cxy += wt * dx * dy;
        st.cyy += wt * dy * dy;
    }

    std::sort(stats.begin(), stats.end(), [](const ClusterStats& a, const ClusterStats& b) {
        if (a.totalW != b.totalW) return a.totalW > b.totalW;
        return a.id < b.id;
    });

    const double minHalfLen = qMax(8.0, shortSide * 0.045);
    const double maxHalfLen = qMax(minHalfLen + 4.0, shortSide * 0.165);
    const float minStripClearance = float(qMax(10.0, shortSide * 0.045));

    for (const ClusterStats& st : stats) {
        if (result.size() >= kCount) break;
        if (st.count < 3 || st.totalW <= 1e-6) continue;

        const double vxx = st.cxx / st.totalW;
        const double vxy = st.cxy / st.totalW;
        const double vyy = st.cyy / st.totalW;

        // 2x2 对称协方差矩阵的最大特征值与主特征向量
        const double trace = vxx + vyy;
        const double diff = vxx - vyy;
        const double disc = std::sqrt(qMax(0.0, diff * diff + 4.0 * vxy * vxy));
        const double lambdaMax = 0.5 * (trace + disc);

        double ux = 1.0, uy = 0.0;
        if (disc > 1e-4) {
            const double angle = 0.5 * std::atan2(2.0 * vxy, diff);
            ux = std::cos(angle);
            uy = std::sin(angle);
        } else {
            // 近圆形区域按板子长边方向放置细灯条
            if (h > w) { ux = 0.0; uy = 1.0; }
        }

        // 若质心因凹形透光区落在了不安全位置，吸附到本簇最近的有效样本点
        double centerX = st.cx;
        double centerY = st.cy;
        if (!pointInsideSafeBoard(boardShape, centerX, centerY, w, h, edgeMargin)) {
            double bestD2 = 1e30;
            for (const Sample& sp : samples) {
                if (sp.cluster != st.id) continue;
                const double dx = double(sp.x) - st.cx;
                const double dy = double(sp.y) - st.cy;
                const double d2 = dx * dx + dy * dy;
                if (d2 < bestD2) {
                    bestD2 = d2;
                    centerX = double(sp.x);
                    centerY = double(sp.y);
                }
            }
        }

        // 结合主轴标准差确定细灯条半长，并按安全板框向内裁剪
        const double halfLen = qBound(minHalfLen, 1.30 * std::sqrt(qMax(0.0, lambdaMax)), maxHalfLen);
        auto trimEndpoint = [&](double sign) -> QPointF {
            double len = halfLen;
            for (int tries = 0; tries < 10; ++tries) {
                const double ex = centerX + sign * ux * len;
                const double ey = centerY + sign * uy * len;
                if (pointInsideSafeBoard(boardShape, ex, ey, w, h, edgeMargin)) {
                    return QPointF(ex, ey);
                }
                len *= 0.78;
            }
            return QPointF(qBound(edgeMargin, centerX, double(w - 1) - edgeMargin),
                           qBound(edgeMargin, centerY, double(h - 1) - edgeMargin));
        };

        const QPointF p0 = trimEndpoint(-1.0);
        const QPointF p1 = trimEndpoint(+1.0);

        // 端点安全不代表整条线段安全：孔位或凹形板框可能让灯条中段穿过禁区。
        // 沿线段按约 4px 采样复核，不安全时两端同步向质心收缩，仍不安全则放弃该簇。
        auto segmentSafe = [&](const QPointF& a, const QPointF& b) {
            const double len = std::hypot(b.x() - a.x(), b.y() - a.y());
            const int steps = qMax(8, int(std::ceil(len / 4.0)));
            for (int i = 0; i <= steps; ++i) {
                const double t = double(i) / double(steps);
                const double px = a.x() + (b.x() - a.x()) * t;
                const double py = a.y() + (b.y() - a.y()) * t;
                if (!pointInsideSafeBoard(boardShape, px, py, w, h, edgeMargin))
                    return false;
            }
            return true;
        };
        // 从质心沿灯条方向向外逐段推进，遇到第一个不安全点就停在上一个安全位置；
        // 这样孔洞位于质心与端点之间时，端点会停在孔边，而不会被收缩进孔内。
        auto trimRayToSafe = [&](const QPointF& endpoint) {
            const double dx = endpoint.x() - centerX;
            const double dy = endpoint.y() - centerY;
            const double len = std::hypot(dx, dy);
            if (len < 1e-6) return QPointF(centerX, centerY);
            const int steps = qMax(8, int(std::ceil(len / 2.0)));
            double lastSafeT = 0.0;
            for (int i = 1; i <= steps; ++i) {
                const double t = double(i) / double(steps);
                if (!pointInsideSafeBoard(boardShape, centerX + dx * t, centerY + dy * t, w, h, edgeMargin))
                    break;
                lastSafeT = t;
            }
            return QPointF(centerX + dx * lastSafeT, centerY + dy * lastSafeT);
        };
        const QPointF s0 = trimRayToSafe(p0);
        const QPointF s1 = trimRayToSafe(p1);
        if (!segmentSafe(s0, s1)) continue;
        if (std::hypot(s1.x() - s0.x(), s1.y() - s0.y()) < 2.0) continue;

        bool overlaps = false;
        for (const LEDStrip& existing : result) {
            const float dist = segmentToSegmentDistance(s0, s1, QPointF(existing.start), QPointF(existing.end));
            if (dist < minStripClearance) {
                overlaps = true;
                break;
            }
        }
        if (overlaps) continue;

        LEDStrip strip;
        strip.start = QPoint(qBound(0, int(std::round(s0.x())), w - 1),
                             qBound(0, int(std::round(s0.y())), h - 1));
        strip.end   = QPoint(qBound(0, int(std::round(s1.x())), w - 1),
                             qBound(0, int(std::round(s1.y())), h - 1));
        strip.radius = ledRadius;
        strip.color = (st.colorW > 1e-6)
            ? normalizeLedFilamentColor(st.sumR / st.colorW, st.sumG / st.colorW, st.sumB / st.colorW)
            : QColor(255, 246, 226);
        result.append(strip);
    }

    return result;
}

QVector<LEDStrip> LEDLayoutEngine::autoSuggestForAssembly(
    const QImage& srcImage,
    const QImage& bottomMask,
    const QImage& copperMask,
    int targetCount,
    int ledRadius,
    const BoardShapeConfig& boardShape,
    const BacklightAssemblyConfig& assemblyCfg)
{
    if (!assemblyCfg.enabled || assemblyCfg.lightSourceMode == BacklightAssemblyConfig::FreeStrip) {
        return autoSuggestLEDs(srcImage, bottomMask, copperMask, targetCount, ledRadius, boardShape);
    }

    QVector<LEDStrip> result;
    if (srcImage.isNull() || targetCount <= 0) return result;
    const int w = srcImage.width();
    const int h = srcImage.height();
    if (w <= 2 || h <= 2) return result;

    const QImage src = (srcImage.format() == QImage::Format_RGB32 || srcImage.format() == QImage::Format_ARGB32)
        ? srcImage : srcImage.convertToFormat(QImage::Format_RGB32);
    const BoardShape::PixelGeometry maskGeom = BoardShape::resolvePixelGeometry(boardShape, QSize(w, h), false);
    const bool bottomDirect = !bottomMask.isNull() && bottomMask.size() == srcImage.size();
    const bool bottomPadded = !bottomDirect && !bottomMask.isNull()
        && bottomMask.width() == maskGeom.width && bottomMask.height() == maskGeom.height;
    const bool copperDirect = !copperMask.isNull() && copperMask.size() == srcImage.size();
    const bool copperPadded = !copperDirect && !copperMask.isNull()
        && copperMask.width() == maskGeom.width && copperMask.height() == maskGeom.height;
    auto normalizeMask = [&](const QImage& mask, bool direct, bool padded) {
        if (mask.isNull()) return QImage();
        QImage out = mask;
        if (!direct && !padded)
            out = out.scaled(src.size(), Qt::IgnoreAspectRatio, Qt::FastTransformation);
        if (out.format() != QImage::Format_RGB32 && out.format() != QImage::Format_ARGB32)
            out = out.convertToFormat(QImage::Format_RGB32);
        return out;
    };
    const QImage bottomFull = normalizeMask(bottomMask, bottomDirect, bottomPadded);
    const QImage copperFull = normalizeMask(copperMask, copperDirect, copperPadded);
    const bool hasBottom = !bottomFull.isNull();
    const bool hasCopper = !copperFull.isNull();

    const QSizeF physMm = BacklightAssembly::resolveBoardPhysicalMm(boardShape, QSize(w, h));
    const double pxPerMm = 0.5 * (double(w) / physMm.width() + double(h) / physMm.height());
    const double shortSide = double(qMin(w, h));
    const double edgeMargin = qMax(4.0, qMax(shortSide * 0.030, 2.2 * pxPerMm));

    // 计算铜柱禁布圆（所有灯珠与灯丝焊盘均严格避开铜柱外径 + 1.5mm 安全距）
    const QVector<QPointF> standoffsNorm = BacklightAssembly::computeStandoffPositionsNorm(assemblyCfg, boardShape, QSize(w, h));
    const double standoffExclPx = (0.5 * BacklightAssembly::standoffOuterDiameterMm(assemblyCfg.standoffSpec) + 1.6) * pxPerMm;
    QVector<QPointF> standoffCentersPx;
    standoffCentersPx.reserve(standoffsNorm.size());
    for (const QPointF& sn : standoffsNorm) {
        standoffCentersPx.append(QPointF(sn.x() * double(w), sn.y() * double(h)));
    }

    auto pointSafeAll = [&](double x, double y, double extraMarginPx) -> bool {
        if (!pointInsideSafeBoard(boardShape, x, y, w, h, qMax(edgeMargin, extraMarginPx))) return false;
        for (const QPointF& sc : standoffCentersPx) {
            if (std::hypot(x - sc.x(), y - sc.y()) < standoffExclPx + extraMarginPx * 0.35) return false;
        }
        return true;
    };

    const int maxGrid = 200;
    const int longSide = qMax(w, h);
    const int step = qMax(1, int(std::ceil(double(longSide) / double(maxGrid))));
    const int gw = (w + step - 1) / step;
    const int gh = (h + step - 1) / step;

    struct Sample {
        float x = 0.0f, y = 0.0f, weight = 0.0f;
        float r = 255.0f, g = 248.0f, b = 230.0f;
        int cluster = -1;
    };
    QVector<float> gridWeights(gw * gh, 0.0f);
    QVector<Sample> samples;
    samples.reserve((gw * gh) / 3);

    auto collectSamples = [&](bool requireTransmissive) {
        samples.clear();
        std::fill(gridWeights.begin(), gridWeights.end(), 0.0f);
        for (int gy = 0; gy < gh; ++gy) {
            const int sy = qMin(h - 1, gy * step + step / 2);
            const QRgb* sRow = reinterpret_cast<const QRgb*>(src.constScanLine(sy));
            const int bRowY = sy + (bottomPadded ? maskGeom.padTop : 0);
            const int cRowY = sy + (copperPadded ? maskGeom.padTop : 0);
            const QRgb* bRow = (hasBottom && bRowY >= 0 && bRowY < bottomFull.height())
                ? reinterpret_cast<const QRgb*>(bottomFull.constScanLine(bRowY)) : nullptr;
            const QRgb* cRow = (hasCopper && cRowY >= 0 && cRowY < copperFull.height())
                ? reinterpret_cast<const QRgb*>(copperFull.constScanLine(cRowY)) : nullptr;
            for (int gx = 0; gx < gw; ++gx) {
                const int sx = qMin(w - 1, gx * step + step / 2);
                if (!pointSafeAll(double(sx), double(sy), edgeMargin)) continue;
                const int bx = sx + (bottomPadded ? maskGeom.padLeft : 0);
                const int cx = sx + (copperPadded ? maskGeom.padLeft : 0);
                const bool bottomOpen = !bRow || ((bRow[qBound(0, bx, bottomFull.width() - 1)] & 0xFFu) > 128u);
                const bool copperFree = !cRow || ((cRow[qBound(0, cx, copperFull.width() - 1)] & 0xFFu) <= 128u);
                if (requireTransmissive && !(bottomOpen && copperFree)) continue;
                const QColor c = QColor::fromRgb(sRow[sx]);
                const int val = c.value();
                if (!requireTransmissive && val < 70) continue;
                const float lum = float(val) / 255.0f;
                const float sat = float(c.saturation()) / 255.0f;
                const float wt = (0.40f + 0.60f * lum) * (1.0f + 0.30f * sat);
                gridWeights[gy * gw + gx] = wt;
                Sample sp;
                sp.x = float(sx); sp.y = float(sy); sp.weight = wt;
                sp.r = float(c.red()); sp.g = float(c.green()); sp.b = float(c.blue());
                samples.append(sp);
            }
        }
    };
    collectSamples(hasBottom || hasCopper);
    if (samples.size() < 6) collectSamples(false);
    if (samples.isEmpty()) return result;

    const bool isPointMode = (assemblyCfg.lightSourceMode == BacklightAssemblyConfig::SmdPoint);
    const int kCount = isPointMode ? qBound(1, targetCount, 30) : qBound(1, targetCount, 12);

    // 确定性最远点加权初始化
    QVector<QPointF> centers;
    centers.reserve(kCount);
    int firstIdx = 0;
    float bestDensity = -1.0f;
    for (int i = 0; i < samples.size(); ++i) {
        const int gx = qBound(0, int(samples[i].x) / step, gw - 1);
        const int gy = qBound(0, int(samples[i].y) / step, gh - 1);
        float localSum = 0.0f;
        for (int dy = -2; dy <= 2; ++dy) {
            const int yy = gy + dy;
            if (yy < 0 || yy >= gh) continue;
            for (int dx = -2; dx <= 2; ++dx) {
                const int xx = gx + dx;
                if (xx < 0 || xx >= gw) continue;
                localSum += gridWeights[yy * gw + xx];
            }
        }
        if (localSum > bestDensity) { bestDensity = localSum; firstIdx = i; }
    }
    centers.append(QPointF(samples[firstIdx].x, samples[firstIdx].y));

    const double minSeedDist = isPointMode
        ? qMax(8.0, qMax(5.0 * pxPerMm, shortSide * 0.055))
        : qMax(14.0, qMax(8.0 * pxPerMm, shortSide * 0.09));
    for (int k = 1; k < kCount; ++k) {
        int bestIdx = -1;
        double bestScore = -1.0;
        for (int i = 0; i < samples.size(); ++i) {
            double minD2 = 1e30;
            for (const QPointF& c : centers) {
                const double dx = double(samples[i].x) - c.x();
                const double dy = double(samples[i].y) - c.y();
                minD2 = qMin(minD2, dx * dx + dy * dy);
            }
            if (minD2 < minSeedDist * minSeedDist) continue;
            const double score = minD2 * double(samples[i].weight);
            if (score > bestScore) { bestScore = score; bestIdx = i; }
        }
        if (bestIdx < 0) break;
        centers.append(QPointF(samples[bestIdx].x, samples[bestIdx].y));
    }

    const int actualK = centers.size();
    if (actualK <= 0) return result;

    // 加权 K-Means 迭代
    for (int iter = 0; iter < 8; ++iter) {
        QVector<double> sumX(actualK, 0.0), sumY(actualK, 0.0), sumW(actualK, 0.0);
        for (Sample& sp : samples) {
            int bestC = 0;
            double bestD2 = 1e30;
            for (int c = 0; c < actualK; ++c) {
                const double dx = double(sp.x) - centers[c].x();
                const double dy = double(sp.y) - centers[c].y();
                const double d2 = dx * dx + dy * dy;
                if (d2 < bestD2) { bestD2 = d2; bestC = c; }
            }
            sp.cluster = bestC;
            sumX[bestC] += double(sp.x) * double(sp.weight);
            sumY[bestC] += double(sp.y) * double(sp.weight);
            sumW[bestC] += double(sp.weight);
        }
        for (int c = 0; c < actualK; ++c) {
            if (sumW[c] > 1e-6) centers[c] = QPointF(sumX[c] / sumW[c], sumY[c] / sumW[c]);
        }
    }

    struct ClusterStats {
        int id = 0;
        double totalW = 0.0;
        int count = 0;
        double cx = 0.0, cy = 0.0;
        double cxx = 0.0, cxy = 0.0, cyy = 0.0;
        double sumR = 0.0, sumG = 0.0, sumB = 0.0, colorW = 0.0;
    };
    QVector<ClusterStats> stats(actualK);
    for (int c = 0; c < actualK; ++c) stats[c].id = c;
    for (const Sample& sp : samples) {
        if (sp.cluster < 0 || sp.cluster >= actualK) continue;
        ClusterStats& st = stats[sp.cluster];
        const double wt = double(sp.weight);
        st.totalW += wt;
        st.count += 1;
        st.cx += double(sp.x) * wt;
        st.cy += double(sp.y) * wt;
        const double cw = wt * (0.4 + 0.6 * (std::max({sp.r, sp.g, sp.b}) / 255.0));
        st.sumR += double(sp.r) * cw;
        st.sumG += double(sp.g) * cw;
        st.sumB += double(sp.b) * cw;
        st.colorW += cw;
    }
    for (ClusterStats& st : stats) {
        if (st.totalW > 1e-6) { st.cx /= st.totalW; st.cy /= st.totalW; }
    }
    for (const Sample& sp : samples) {
        if (sp.cluster < 0 || sp.cluster >= actualK) continue;
        ClusterStats& st = stats[sp.cluster];
        const double dx = double(sp.x) - st.cx;
        const double dy = double(sp.y) - st.cy;
        const double wt = double(sp.weight);
        st.cxx += wt * dx * dx;
        st.cxy += wt * dx * dy;
        st.cyy += wt * dy * dy;
    }
    std::sort(stats.begin(), stats.end(), [](const ClusterStats& a, const ClusterStats& b) {
        if (a.totalW != b.totalW) return a.totalW > b.totalW;
        return a.id < b.id;
    });

    auto pickCatalogColor = [&](const ClusterStats& st, int& outColorId) -> QColor {
        if (assemblyCfg.fixedCatalogColor >= 0 && assemblyCfg.fixedCatalogColor < BacklightAssemblyConfig::CatalogColorCount) {
            outColorId = assemblyCfg.fixedCatalogColor;
            return BacklightAssembly::catalogColorInfo(outColorId).renderColor;
        }
        const QColor sampled = (st.colorW > 1e-6)
            ? QColor(qBound(0, int(std::round(st.sumR / st.colorW)), 255),
                     qBound(0, int(std::round(st.sumG / st.colorW)), 255),
                     qBound(0, int(std::round(st.sumB / st.colorW)), 255))
            : QColor(255, 224, 158);
        outColorId = BacklightAssembly::matchCatalogColor(sampled);
        return BacklightAssembly::catalogColorInfo(outColorId).renderColor;
    };

    if (isPointMode) {
        const auto smdInfo = BacklightAssembly::smdPackageInfo(assemblyCfg.smdPackage);
        const double minPointGapPx = qMax(8.0, (smdInfo.lengthMm + 3.0) * pxPerMm);
        const double ptMargin = qMax(edgeMargin, (0.5 * smdInfo.lengthMm + 1.5) * pxPerMm);
        for (const ClusterStats& st : stats) {
            if (result.size() >= kCount) break;
            if (st.count < 2 || st.totalW <= 1e-6) continue;
            double cx = st.cx, cy = st.cy;
            if (!pointSafeAll(cx, cy, ptMargin)) {
                double bestD2 = 1e30;
                bool found = false;
                for (const Sample& sp : samples) {
                    if (sp.cluster != st.id) continue;
                    if (!pointSafeAll(double(sp.x), double(sp.y), ptMargin)) continue;
                    const double d2 = std::pow(double(sp.x) - st.cx, 2) + std::pow(double(sp.y) - st.cy, 2);
                    if (d2 < bestD2) { bestD2 = d2; cx = double(sp.x); cy = double(sp.y); found = true; }
                }
                if (!found) continue;
            }
            bool clash = false;
            for (const LEDStrip& ex : result) {
                if (std::hypot(cx - double(ex.start.x()), cy - double(ex.start.y())) < minPointGapPx) {
                    clash = true;
                    break;
                }
            }
            if (clash) continue;

            LEDStrip pt;
            const QPoint qp(qBound(0, int(std::round(cx)), w - 1), qBound(0, int(std::round(cy)), h - 1));
            pt.start = qp;
            pt.end = qp;
            pt.radius = ledRadius;
            pt.isPoint = true;
            pt.smdPackage = assemblyCfg.smdPackage;
            pt.filamentLengthMm = 0;
            pt.color = pickCatalogColor(st, pt.catalogColorId);
            result.append(pt);
        }
        return result;
    }

    // DiscreteFilament 模式：仅允许从勾选的市售 26mm / 38mm / 53mm 规格中选取物理定长灯丝
    QVector<int> allowedLengthsMm;
    if (assemblyCfg.allowFil26mm) allowedLengthsMm.append(26);
    if (assemblyCfg.allowFil38mm) allowedLengthsMm.append(38);
    if (assemblyCfg.allowFil53mm) allowedLengthsMm.append(53);
    if (allowedLengthsMm.isEmpty()) allowedLengthsMm.append(26);

    const float minFilClearPx = float(qMax(8.0, 4.2 * pxPerMm));
    const double padMarginPx = qMax(edgeMargin, 2.0 * pxPerMm);
    const double filStandoffClearPx = (0.5 * BacklightAssembly::standoffOuterDiameterMm(assemblyCfg.standoffSpec) + 1.2) * pxPerMm;

    auto pointSafeFil = [&](double x, double y) -> bool {
        if (!pointInsideSafeBoard(boardShape, x, y, w, h, padMarginPx)) return false;
        for (const QPointF& sc : standoffCentersPx) {
            if (std::hypot(x - sc.x(), y - sc.y()) < filStandoffClearPx) return false;
        }
        return true;
    };

    auto segmentSafeAll = [&](const QPointF& a, const QPointF& b) -> bool {
        if (!pointSafeFil(a.x(), a.y()) || !pointSafeFil(b.x(), b.y())) return false;
        const double len = std::hypot(b.x() - a.x(), b.y() - a.y());
        const int steps = qMax(10, int(std::ceil(len / 4.0)));
        for (int i = 1; i < steps; ++i) {
            const double t = double(i) / double(steps);
            if (!pointSafeFil(a.x() + (b.x() - a.x()) * t, a.y() + (b.y() - a.y()) * t)) {
                return false;
            }
        }
        return true;
    };

    // 评估一根候选灯丝沿发光段覆盖的透光权重（越高越贴合透光区）
    auto scoreSegmentCoverage = [&](const QPointF& a, const QPointF& b, double& outR, double& outG, double& outB) -> double {
        double score = 0.0;
        double sr = 0.0, sg = 0.0, sb = 0.0, cw = 0.0;
        const int evalPts = 13;
        for (int i = 0; i < evalPts; ++i) {
            const double t = 0.10 + 0.80 * (double(i) / double(evalPts - 1));
            const int px = qBound(0, int(std::round(a.x() + (b.x() - a.x()) * t)), w - 1);
            const int py = qBound(0, int(std::round(a.y() + (b.y() - a.y()) * t)), h - 1);
            const int gx = qBound(0, px / step, gw - 1);
            const int gy = qBound(0, py / step, gh - 1);
            const float wt = gridWeights[gy * gw + gx];
            score += double(wt) + 0.05;
            if (wt > 0.01f) {
                const QRgb rgb = src.pixel(px, py);
                sr += double(qRed(rgb)) * double(wt);
                sg += double(qGreen(rgb)) * double(wt);
                sb += double(qBlue(rgb)) * double(wt);
                cw += double(wt);
            }
        }
        if (cw > 1e-6) {
            outR = sr / cw; outG = sg / cw; outB = sb / cw;
        } else {
            outR = 255.0; outG = 224.0; outB = 158.0;
        }
        return score;
    };

    auto clashesExisting = [&](const QPointF& p0, const QPointF& p1) -> bool {
        for (const LEDStrip& existing : result) {
            if (segmentToSegmentDistance(p0, p1, QPointF(existing.start), QPointF(existing.end)) < minFilClearPx) {
                return true;
            }
        }
        return false;
    };

    // 1. 基于透光簇优先放置（同时测试主轴角 + 标准水平0°/垂直90°/±45°角，并在2D方向大幅滑移寻找板内最优位置）
    for (const ClusterStats& st : stats) {
        if (result.size() >= kCount) break;
        if (st.count < 2 || st.totalW <= 1e-6) continue;

        const double vxx = st.cxx / st.totalW;
        const double vxy = st.cxy / st.totalW;
        const double vyy = st.cyy / st.totalW;
        const double trace = vxx + vyy;
        const double diff = vxx - vyy;
        const double disc = std::sqrt(qMax(0.0, diff * diff + 4.0 * vxy * vxy));
        const double lambdaMax = 0.5 * (trace + disc);
        double ux = 1.0, uy = 0.0;
        if (disc > 1e-4) {
            const double ang = 0.5 * std::atan2(2.0 * vxy, diff);
            ux = std::cos(ang);
            uy = std::sin(ang);
        } else if (h > w) {
            ux = 0.0; uy = 1.0;
        }

        double centerX = qBound(padMarginPx, st.cx, double(w) - padMarginPx);
        double centerY = qBound(padMarginPx, st.cy, double(h) - padMarginPx);

        const double idealLenMm = (2.6 * std::sqrt(qMax(0.0, lambdaMax))) / qMax(1e-4, pxPerMm);
        QVector<int> orderedSpecs = allowedLengthsMm;
        std::sort(orderedSpecs.begin(), orderedSpecs.end(), [idealLenMm](int a, int b) {
            return std::abs(double(a) - idealLenMm) < std::abs(double(b) - idealLenMm);
        });

        const double baseAngle = std::atan2(uy, ux);
        const double kRad = 3.14159265358979323846 / 180.0;
        const QVector<double> candAngles = {
            baseAngle,
            0.0,
            90.0 * kRad,
            45.0 * kRad,
            -45.0 * kRad,
            baseAngle + 90.0 * kRad,
            30.0 * kRad,
            -30.0 * kRad,
            60.0 * kRad,
            -60.0 * kRad
        };

        bool placed = false;
        QPointF bestP0, bestP1;
        int bestSpecMm = 0;
        double bestScore = -1.0;

        for (int specMm : orderedSpecs) {
            const double halfLenPx = 0.5 * double(specMm) * pxPerMm;
            // 若该规格物理长度本身就超出板框对角安全跨度，直接跳过尝试更短规格
            if (double(specMm) + 4.0 > std::hypot(physMm.width(), physMm.height())) continue;

            for (double a : candAngles) {
                const double dx = std::cos(a);
                const double dy = std::sin(a);
                const double nx = -dy;
                const double ny = dx;

                // 先把中心拉回能容纳该角度半长的安全区间内，再做轴向 + 法向多点搜索
                const double reqX = std::abs(dx) * halfLenPx + padMarginPx + 1.0;
                const double reqY = std::abs(dy) * halfLenPx + padMarginPx + 1.0;
                if (reqX * 2.0 > double(w) || reqY * 2.0 > double(h)) continue;
                const double clampedCx = qBound(reqX, centerX, double(w) - reqX);
                const double clampedCy = qBound(reqY, centerY, double(h) - reqY);

                static const double kAxialShifts[] = {0.0, 0.25, -0.25, 0.55, -0.55, 0.85, -0.85};
                static const double kNormShifts[]  = {0.0, 0.22, -0.22, 0.45, -0.45};
                for (double af : kAxialShifts) {
                    for (double nf : kNormShifts) {
                        const double mx = qBound(reqX, clampedCx + dx * (af * halfLenPx) + nx * (nf * halfLenPx), double(w) - reqX);
                        const double my = qBound(reqY, clampedCy + dy * (af * halfLenPx) + ny * (nf * halfLenPx), double(h) - reqY);
                        const QPointF p0(mx - dx * halfLenPx, my - dy * halfLenPx);
                        const QPointF p1(mx + dx * halfLenPx, my + dy * halfLenPx);
                        if (!segmentSafeAll(p0, p1)) continue;
                        if (clashesExisting(p0, p1)) continue;

                        double dr = 0.0, dg = 0.0, db = 0.0;
                        const double cov = scoreSegmentCoverage(p0, p1, dr, dg, db);
                        const double distPen = std::hypot(mx - centerX, my - centerY) / qMax(1.0, shortSide);
                        const double sc = cov - distPen * 1.2;
                        if (sc > bestScore) {
                            bestScore = sc;
                            bestP0 = p0;
                            bestP1 = p1;
                            bestSpecMm = specMm;
                            placed = true;
                        }
                    }
                }
            }
            if (placed) break;
        }
        if (!placed) continue;

        LEDStrip fil;
        fil.start = QPoint(qBound(0, int(std::round(bestP0.x())), w - 1),
                           qBound(0, int(std::round(bestP0.y())), h - 1));
        fil.end   = QPoint(qBound(0, int(std::round(bestP1.x())), w - 1),
                           qBound(0, int(std::round(bestP1.y())), h - 1));
        fil.radius = ledRadius;
        fil.isPoint = false;
        fil.filamentLengthMm = bestSpecMm;
        fil.color = pickCatalogColor(st, fil.catalogColorId);
        result.append(fil);
    }

    // 2. 全板滑动网格兜底：当透光质心靠近边角/铜柱导致簇放置不足目标数（甚至为 0）时，
    //    在板内安全区域按水平/垂直/斜向全局扫描，按覆盖透光权重贪心补足灯丝
    if (result.size() < kCount) {
        QVector<int> shortFirst = allowedLengthsMm;
        std::sort(shortFirst.begin(), shortFirst.end()); // 最容易放进板框的规格兜底优先
        const double kRad = 3.14159265358979323846 / 180.0;
        const QVector<double> scanAngles = {0.0, 90.0 * kRad, 45.0 * kRad, -45.0 * kRad};

        while (result.size() < kCount) {
            bool foundAny = false;
            QPointF bestP0, bestP1;
            int bestSpecMm = 0;
            double bestScore = -1.0;
            double bestR = 255.0, bestG = 224.0, bestB = 158.0;

            for (int specMm : shortFirst) {
                const double halfLenPx = 0.5 * double(specMm) * pxPerMm;
                for (double a : scanAngles) {
                    const double dx = std::cos(a);
                    const double dy = std::sin(a);
                    const double reqX = std::abs(dx) * halfLenPx + padMarginPx + 1.0;
                    const double reqY = std::abs(dy) * halfLenPx + padMarginPx + 1.0;
                    if (reqX * 2.0 > double(w) || reqY * 2.0 > double(h)) continue;

                    const int nxSteps = 7;
                    const int nySteps = 7;
                    for (int iy = 0; iy < nySteps; ++iy) {
                        const double fy = (nySteps == 1) ? 0.5 : (double(iy) / double(nySteps - 1));
                        const double my = reqY + fy * (double(h) - 2.0 * reqY);
                        for (int ix = 0; ix < nxSteps; ++ix) {
                            const double fx = (nxSteps == 1) ? 0.5 : (double(ix) / double(nxSteps - 1));
                            const double mx = reqX + fx * (double(w) - 2.0 * reqX);
                            const QPointF p0(mx - dx * halfLenPx, my - dy * halfLenPx);
                            const QPointF p1(mx + dx * halfLenPx, my + dy * halfLenPx);
                            if (!segmentSafeAll(p0, p1)) continue;
                            if (clashesExisting(p0, p1)) continue;

                            double cr = 255.0, cg = 224.0, cb = 158.0;
                            const double cov = scoreSegmentCoverage(p0, p1, cr, cg, cb);
                            if (cov > bestScore) {
                                bestScore = cov;
                                bestP0 = p0;
                                bestP1 = p1;
                                bestSpecMm = specMm;
                                bestR = cr; bestG = cg; bestB = cb;
                                foundAny = true;
                            }
                        }
                    }
                }
            }
            if (!foundAny) break;

            LEDStrip fil;
            fil.start = QPoint(qBound(0, int(std::round(bestP0.x())), w - 1),
                               qBound(0, int(std::round(bestP0.y())), h - 1));
            fil.end   = QPoint(qBound(0, int(std::round(bestP1.x())), w - 1),
                               qBound(0, int(std::round(bestP1.y())), h - 1));
            fil.radius = ledRadius;
            fil.isPoint = false;
            fil.filamentLengthMm = bestSpecMm;
            if (assemblyCfg.fixedCatalogColor >= 0 && assemblyCfg.fixedCatalogColor < BacklightAssemblyConfig::CatalogColorCount) {
                fil.catalogColorId = assemblyCfg.fixedCatalogColor;
            } else {
                fil.catalogColorId = BacklightAssembly::matchCatalogColor(
                    QColor(qBound(0, int(std::round(bestR)), 255),
                           qBound(0, int(std::round(bestG)), 255),
                           qBound(0, int(std::round(bestB)), 255)));
            }
            fil.color = BacklightAssembly::catalogColorInfo(fil.catalogColorId).renderColor;
            result.append(fil);
        }
    }

    return result;
}

QImage LEDLayoutEngine::generateLEDPreviewImage(
    int width,
    int height,
    const QVector<LEDStrip>& ledStrips)
{
    QImage imgLED_Preview(width, height, QImage::Format_RGB32);
    imgLED_Preview.fill(Qt::black);

    QPainter pLED(&imgLED_Preview);
    pLED.setRenderHint(QPainter::Antialiasing);

    for (const auto& s : ledStrips) {
        if (s.isPoint) {
            const qreal r = qBound<qreal>(3.0, width / 260.0, 7.0);
            pLED.setPen(Qt::NoPen);
            pLED.setBrush(s.color);
            pLED.drawEllipse(QPointF(s.start), r, r);
        } else {
            const qreal ledLineWidth = qBound<qreal>(1.5, width / 550.0, 3.5);
            pLED.setPen(QPen(s.color, ledLineWidth, Qt::SolidLine, Qt::RoundCap));
            pLED.drawLine(s.start, s.end);
        }
    }
    pLED.end();

    return imgLED_Preview;
}

void LEDLayoutEngine::renderCompositeWithLEDs(
    QImage& composite,
    const QVector<LEDStrip>& ledStrips,
    int ledRadius,
    const QImage& copperMask,
    const QImage& bottomMask,
    bool showOverlay,
    int centerAlpha,
    bool forceShowOutlines)
{
    if (composite.isNull()) return;
    if (!showOverlay && !forceShowOutlines) return;
    if (ledStrips.isEmpty() || ledRadius <= 0) return;

    const int w = composite.width();
    const int h = composite.height();

    // 遮罩契约：必须是 32 位格式且与合成图同尺寸。
    // 旧实现直接按 QRgb 步长 scanLine(y)，遮罩偏小会越界读、非 32 位格式会错位读。
    // 尺寸不符时按最近邻缩放补齐，格式不符时转换；两者都为空时才真正禁用对应判定。
    auto normalizeMask = [&](const QImage& src) {
        if (src.isNull()) return QImage();
        QImage out = src;
        if (out.format() != QImage::Format_RGB32 && out.format() != QImage::Format_ARGB32)
            out = out.convertToFormat(QImage::Format_RGB32);
        if (out.size() != QSize(w, h))
            out = out.scaled(QSize(w, h), Qt::IgnoreAspectRatio, Qt::FastTransformation);
        return out;
    };
    const QImage copperFull = normalizeMask(copperMask);
    const QImage bottomFull = normalizeMask(bottomMask);

    if (centerAlpha > 0) {
        // LED-F3：原先分配 4 张全帧 float 缓冲（16 字节/像素，1600 万像素即 256MB），
        // 但灯光只影响各灯条包围矩形（灯条两端 ± ledRadius）内的像素。
        // 这里先求所有灯条影响区域的并集包围盒，只在该盒内分配缓冲；
        // 盒外像素累加值恒为 0，原实现后续对它们直接 continue，故输出完全一致。
        int boxX0 = w, boxY0 = h, boxX1 = -1, boxY1 = -1;
        for (const auto& s : ledStrips) {
            const int minx = qMax(0, qMin(s.start.x(), s.end.x()) - ledRadius);
            const int maxx = qMin(w - 1, qMax(s.start.x(), s.end.x()) + ledRadius);
            const int miny = qMax(0, qMin(s.start.y(), s.end.y()) - ledRadius);
            const int maxy = qMin(h - 1, qMax(s.start.y(), s.end.y()) + ledRadius);
            if (maxx < minx || maxy < miny) continue;
            boxX0 = qMin(boxX0, minx);
            boxY0 = qMin(boxY0, miny);
            boxX1 = qMax(boxX1, maxx);
            boxY1 = qMax(boxY1, maxy);
        }
        if (boxX1 >= boxX0 && boxY1 >= boxY0) {
        const int boxW = boxX1 - boxX0 + 1;
        const int boxH = boxY1 - boxY0 + 1;
        const size_t boxN = size_t(boxW) * size_t(boxH);
        QVector<float> aAcc(int(boxN), 0.0f);
        QVector<float> rAcc(int(boxN), 0.0f);
        QVector<float> gAcc(int(boxN), 0.0f);
        QVector<float> bAcc(int(boxN), 0.0f);

        const float intensityNorm = qBound(0.0f, float(centerAlpha) / 255.0f, 1.0f);
        const float radF = float(ledRadius);

        for (const auto& s : ledStrips) {
            const int minx = qMax(0, qMin(s.start.x(), s.end.x()) - ledRadius);
            const int maxx = qMin(w - 1, qMax(s.start.x(), s.end.x()) + ledRadius);
            const int miny = qMax(0, qMin(s.start.y(), s.end.y()) - ledRadius);
            const int maxy = qMin(h - 1, qMax(s.start.y(), s.end.y()) + ledRadius);
            const float sx = float(s.start.x()), sy = float(s.start.y());
            const float ex = float(s.end.x()), ey = float(s.end.y());
            const float cr = float(s.color.red());
            const float cg = float(s.color.green());
            const float cb = float(s.color.blue());

            for (int y = miny; y <= maxy; ++y) {
                const size_t rowOff = size_t(y - boxY0) * size_t(boxW);
                for (int x = minx; x <= maxx; ++x) {
                    const float d = distanceToSegmentF(float(x), float(y), sx, sy, ex, ey);
                    if (d >= radF) continue;
                    const float atten = computeBacklightAttenuation(d, radF) * intensityNorm;
                    if (atten <= 0.004f) continue;

                    const size_t idx = rowOff + size_t(x - boxX0);
                    aAcc[idx] += atten;
                    rAcc[idx] += cr * atten;
                    gAcc[idx] += cg * atten;
                    bAcc[idx] += cb * atten;
                }
            }
        }

        // 仅在底层开窗且顶层无铜的透光区域清晰透出背光，严禁向阻焊/铜皮渗出雾状光晕
        for (int y = boxY0; y <= boxY1; ++y) {
            QRgb *lineComp = reinterpret_cast<QRgb*>(composite.scanLine(y));
            const QRgb *lineCopper = copperFull.isNull() ? nullptr : reinterpret_cast<const QRgb*>(copperFull.constScanLine(y));
            const QRgb *lineBottom = bottomFull.isNull() ? nullptr : reinterpret_cast<const QRgb*>(bottomFull.constScanLine(y));
            const size_t rowOff = size_t(y - boxY0) * size_t(boxW);

            for (int x = boxX0; x <= boxX1; ++x) {
                const size_t idx = rowOff + size_t(x - boxX0);
                const float totalW = aAcc[idx];
                if (totalW <= 0.004f) continue;

                bool blocked = false;
                if (lineCopper) blocked = (qGray(lineCopper[x]) > 128);
                if (lineBottom) blocked = blocked || (qGray(lineBottom[x]) < 128);
                if (blocked) continue;

                const float invW = 1.0f / totalW;
                const float ovR = qBound(0.0f, rAcc[idx] * invW, 255.0f);
                const float ovG = qBound(0.0f, gAcc[idx] * invW, 255.0f);
                const float ovB = qBound(0.0f, bAcc[idx] * invW, 255.0f);

                const float af = qBound(0.0f, totalW, 1.0f);
                const float baseR = float(qRed(lineComp[x]));
                const float baseG = float(qGreen(lineComp[x]));
                const float baseB = float(qBlue(lineComp[x]));

                // 透射混合：保持画稿边缘锐利清晰，透光处明亮通透
                const int newR = qBound(0, int(std::round(baseR * (1.0f - af * 0.85f) + ovR * (af * 0.92f))), 255);
                const int newG = qBound(0, int(std::round(baseG * (1.0f - af * 0.85f) + ovG * (af * 0.92f))), 255);
                const int newB = qBound(0, int(std::round(baseB * (1.0f - af * 0.85f) + ovB * (af * 0.92f))), 255);
                lineComp[x] = qRgb(newR, newG, newB);
            }
        }
        }
    }

    // 2D 辅助指示：仅在勾选 overlay 时绘制清晰的细灯条位置标线（无发雾光晕）
    if (showOverlay || forceShowOutlines) {
        QPainter p(&composite);
        p.setRenderHint(QPainter::Antialiasing);
        const qreal lineW = qBound<qreal>(2.0, double(w) / 360.0, 5.0);
        const qreal capR = lineW * 0.75;

        for (const auto& s : ledStrips) {
            if (s.isPoint) {
                // 贴片点光源（SMD LED）2D 清晰标注：深色外框 + 白色芯片体 + 银色双焊盘 + 发光芯点
                const qreal chipW = qBound<qreal>(7.0, double(w) / 115.0, 14.0);
                const qreal chipH = chipW * 0.68;
                const QPointF c(s.start);
                p.setPen(QPen(QColor(18, 18, 22, 230), 1.6));
                p.setBrush(QColor(238, 238, 242, 240));
                p.drawRoundedRect(QRectF(c.x() - chipW * 0.5, c.y() - chipH * 0.5, chipW, chipH), 1.5, 1.5);
                // 左右金属焊端
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(215, 200, 155, 245));
                p.drawRect(QRectF(c.x() - chipW * 0.5, c.y() - chipH * 0.45, chipW * 0.22, chipH * 0.90));
                p.drawRect(QRectF(c.x() + chipW * 0.28, c.y() - chipH * 0.45, chipW * 0.22, chipH * 0.90));
                // 中央彩色发光芯片
                p.setBrush(s.color);
                p.drawEllipse(c, chipH * 0.34, chipH * 0.34);
            } else {
                // 细深色描边增强对比，确保灯条在浅色丝印上也一目了然
                p.setPen(QPen(QColor(22, 22, 24, 210), lineW + 2.0, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(s.start, s.end);
                p.setPen(QPen(s.color, lineW, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(s.start, s.end);
                // 两端微型焊盘端点
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(210, 200, 170, 230));
                p.drawEllipse(QPointF(s.start), capR, capR);
                p.drawEllipse(QPointF(s.end), capR, capR);
            }
        }
    }
}
