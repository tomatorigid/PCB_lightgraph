#include "boardshape.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QPainter>
#include <QPainterPath>
#include <QQueue>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSvgRenderer>
#include <QTextStream>
#include <QXmlStreamReader>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

QJsonObject BoardShapeConfig::toJson() const {
    QJsonObject o;
    o["cornerRadiusPct"] = cornerRadiusPct;
    o["holeEnabled"] = holeEnabled;
    o["holeShape"] = holeShape;
    o["holePreset"] = holePreset;
    o["holePosXPct"] = holePosXPct;
    o["holePosYPct"] = holePosYPct;
    o["holeDiameterPct"] = holeDiameterPct;
    o["holeSlotLengthPct"] = holeSlotLengthPct;
    o["holeExternalTab"] = holeExternalTab;
    o["holeMetalRing"] = holeMetalRing;
    o["holeRingWidthPct"] = holeRingWidthPct;
    if (physicalWidthMm > 0.0 && physicalHeightMm > 0.0) {
        o["physicalWidthMm"] = physicalWidthMm;
        o["physicalHeightMm"] = physicalHeightMm;
    }
    if (customOutlineNorm.size() >= 3) {
        QJsonArray pts;
        for (const QPointF& p : customOutlineNorm) {
            QJsonArray pair;
            pair.append(p.x());
            pair.append(p.y());
            pts.append(pair);
        }
        o["customOutlineNorm"] = pts;
    }
    return o;
}

BoardShapeConfig BoardShapeConfig::fromJson(const QJsonObject& obj) {
    BoardShapeConfig c;
    c.cornerRadiusPct = qBound(0, obj.value("cornerRadiusPct").toInt(0), 50);
    c.holeEnabled = obj.value("holeEnabled").toBool(false);
    c.holeShape = qBound(0, obj.value("holeShape").toInt(int(Circle)), int(Slot));
    c.holePreset = qBound(0, obj.value("holePreset").toInt(int(TopCenter)), int(Custom));
    c.holePosXPct = qBound(0, obj.value("holePosXPct").toInt(50), 100);
    c.holePosYPct = qBound(0, obj.value("holePosYPct").toInt(10), 100);
    c.holeDiameterPct = qBound(2, obj.value("holeDiameterPct").toInt(6), 25);
    c.holeSlotLengthPct = qBound(6, obj.value("holeSlotLengthPct").toInt(18), 300);
    c.holeExternalTab = obj.value("holeExternalTab").toBool(false);
    c.holeMetalRing = obj.value("holeMetalRing").toBool(true);
    c.holeRingWidthPct = qBound(1, obj.value("holeRingWidthPct").toInt(2), 10);
    const double pw = obj.value("physicalWidthMm").toDouble(0.0);
    const double ph = obj.value("physicalHeightMm").toDouble(0.0);
    if (std::isfinite(pw) && std::isfinite(ph) && pw > 0.0 && ph > 0.0) {
        c.physicalWidthMm = qBound(1.0, pw, 2000.0);
        c.physicalHeightMm = qBound(1.0, ph, 2000.0);
    }
    if (obj.value("customOutlineNorm").isArray()) {
        const QJsonArray pts = obj.value("customOutlineNorm").toArray();
        c.customOutlineNorm.reserve(pts.size());
        for (const QJsonValue& v : pts) {
            if (!v.isArray()) continue;
            const QJsonArray pair = v.toArray();
            if (pair.size() != 2) continue;
            const double x = pair[0].toDouble(std::numeric_limits<double>::quiet_NaN());
            const double y = pair[1].toDouble(std::numeric_limits<double>::quiet_NaN());
            if (std::isfinite(x) && std::isfinite(y)) {
                c.customOutlineNorm.append(QPointF(qBound(0.0, x, 1.0), qBound(0.0, y, 1.0)));
            }
        }
        if (c.customOutlineNorm.size() < 3) c.customOutlineNorm.clear();
    }
    return c;
}

bool BoardShapeConfig::validateJson(const QJsonObject& obj) {
    auto validInt = [](const QJsonValue& v) {
        const double d = v.toDouble(std::numeric_limits<double>::quiet_NaN());
        return v.isDouble() && std::isfinite(d) && std::floor(d) == d && d >= -1000.0 && d <= 10000.0;
    };
    const QStringList intKeys{"cornerRadiusPct", "holeShape", "holePreset", "holePosXPct", "holePosYPct", "holeDiameterPct", "holeSlotLengthPct", "holeRingWidthPct"};
    for (const QString& k : intKeys) {
        if (obj.contains(k) && !validInt(obj.value(k))) return false;
    }
    const QStringList boolKeys{"holeEnabled", "holeExternalTab", "holeMetalRing"};
    for (const QString& k : boolKeys) {
        if (obj.contains(k) && !obj.value(k).isBool()) return false;
    }
    for (const QString& k : {QStringLiteral("physicalWidthMm"), QStringLiteral("physicalHeightMm")}) {
        if (obj.contains(k)) {
            const double d = obj.value(k).toDouble(std::numeric_limits<double>::quiet_NaN());
            if (!obj.value(k).isDouble() || !std::isfinite(d) || d < 0.0 || d > 5000.0) return false;
        }
    }
    if (obj.contains("customOutlineNorm")) {
        if (!obj.value("customOutlineNorm").isArray()) return false;
        const QJsonArray arr = obj.value("customOutlineNorm").toArray();
        if (arr.size() > 20000) return false;
        for (const QJsonValue& v : arr) {
            if (!v.isArray()) return false;
            const QJsonArray pair = v.toArray();
            if (pair.size() != 2 || !pair[0].isDouble() || !pair[1].isDouble()) return false;
            const double x = pair[0].toDouble();
            const double y = pair[1].toDouble();
            if (!std::isfinite(x) || !std::isfinite(y)) return false;
        }
    }
    return true;
}

namespace BoardShape {

double roundedRectSdf(double x, double y, double w, double h, double r) {
    const double hx = w * 0.5;
    const double hy = h * 0.5;
    const double rc = qBound(0.0, r, qMin(hx, hy));
    const double qx = std::abs(x - hx) - (hx - rc);
    const double qy = std::abs(y - hy) - (hy - rc);
    return std::hypot(qMax(qx, 0.0), qMax(qy, 0.0)) + qMin(qMax(qx, qy), 0.0) - rc;
}

double holeCenterDist(const PixelGeometry& g, double px, double py) {
    const double dx = px - g.holeCenter.x();
    const double dy = py - g.holeCenter.y();
    if (g.slotHalfSpan <= 1e-4) {
        return std::hypot(dx, dy);
    }
    if (g.slotVertical) {
        const double ay = qMax(0.0, std::abs(dy) - g.slotHalfSpan);
        return std::hypot(dx, ay);
    }
    const double ax = qMax(0.0, std::abs(dx) - g.slotHalfSpan);
    return std::hypot(ax, dy);
}

QSize expandedCanvasSize(const BoardShapeConfig& cfg, const QSize& artSize) {
    const PixelGeometry g = resolvePixelGeometry(cfg, artSize, false);
    if (g.width > 0 && g.height > 0) return QSize(g.width, g.height);
    return artSize;
}

namespace {

enum AttachEdge {
    EdgeTop = 0,
    EdgeBottom = 1,
    EdgeLeft = 2,
    EdgeRight = 3
};

static AttachEdge resolveAttachEdge(const BoardShapeConfig& cfg) {
    switch (cfg.holePreset) {
    case BoardShapeConfig::TopCenter:
    case BoardShapeConfig::TopLeft:
    case BoardShapeConfig::TopRight:
        return EdgeTop;
    case BoardShapeConfig::BottomCenter:
    case BoardShapeConfig::BottomLeft:
    case BoardShapeConfig::BottomRight:
        return EdgeBottom;
    case BoardShapeConfig::LeftCenter:
        return EdgeLeft;
    case BoardShapeConfig::RightCenter:
        return EdgeRight;
    default: {
        const int x = qBound(0, cfg.holePosXPct, 100);
        const int y = qBound(0, cfg.holePosYPct, 100);
        const int dTop = y;
        const int dBot = 100 - y;
        const int dLeft = x;
        const int dRight = 100 - x;
        const int m = qMin(qMin(dTop, dBot), qMin(dLeft, dRight));
        if (m == dTop) return EdgeTop;
        if (m == dBot) return EdgeBottom;
        if (m == dLeft) return EdgeLeft;
        return EdgeRight;
    }
    }
}

static QImage padImageWithMargins(
    const QImage& src,
    int padL, int padT, int padR, int padB,
    QRgb fillPixel,
    QImage::Format forceFormat = QImage::Format_Invalid)
{
    if (src.isNull()) return src;
    if (padL == 0 && padT == 0 && padR == 0 && padB == 0) {
        if (forceFormat != QImage::Format_Invalid && src.format() != forceFormat) {
            return src.convertToFormat(forceFormat);
        }
        return src;
    }
    const QImage::Format dstFmt = (forceFormat != QImage::Format_Invalid)
        ? forceFormat
        : ((src.format() == QImage::Format_ARGB32 || src.format() == QImage::Format_ARGB32_Premultiplied)
            ? src.format()
            : QImage::Format_RGB32);
    const QImage srcConv = (src.format() == dstFmt) ? src : src.convertToFormat(dstFmt);
    QImage dst(src.width() + padL + padR, src.height() + padT + padB, dstFmt);
    dst.fill(QColor::fromRgba(fillPixel));
    const int copyBytes = srcConv.width() * 4;
    for (int y = 0; y < srcConv.height(); ++y) {
        const uchar* sRow = srcConv.constScanLine(y);
        uchar* dRow = dst.scanLine(y + padT) + padL * 4;
        std::memcpy(dRow, sRow, size_t(copyBytes));
    }
    return dst;
}

static QPolygonF buildMainOutlinePolygonInCanvas(
    const BoardShapeConfig& cfg,
    double artW,
    double artH,
    double offsetX,
    double offsetY,
    bool mirrorX)
{
    QPolygonF poly;
    if (cfg.hasCustomOutline()) {
        poly.reserve(cfg.customOutlineNorm.size());
        for (const QPointF& p : cfg.customOutlineNorm) {
            const double nx = mirrorX ? (1.0 - p.x()) : p.x();
            const QPointF pt(offsetX + nx * artW, offsetY + p.y() * artH);
            if (poly.isEmpty() || std::hypot(pt.x() - poly.last().x(), pt.y() - poly.last().y()) > 1e-4) {
                poly.append(pt);
            }
        }
        if (poly.size() > 1 && std::hypot(poly.first().x() - poly.last().x(), poly.first().y() - poly.last().y()) < 1e-4) {
            poly.removeLast();
        }
        // 确保逆时针（图像坐标系 Y 向下时 signedArea < 0 代表视觉 CCW，统一标准即可，QPainterPath 自动处理）
        return poly;
    }

    const double shortSide = qMin(artW, artH);
    const double r = qBound(0.0, (qBound(0, cfg.cornerRadiusPct, 50) / 100.0) * shortSide, qMin(artW, artH) * 0.5 - 0.1);
    if (r <= 0.25) {
        poly << QPointF(offsetX, offsetY)
             << QPointF(offsetX + artW, offsetY)
             << QPointF(offsetX + artW, offsetY + artH)
             << QPointF(offsetX, offsetY + artH);
        return poly;
    }

    const int segs = 16;
    const double cx[4] = { offsetX + artW - r, offsetX + r, offsetX + r, offsetX + artW - r };
    const double cy[4] = { offsetY + r, offsetY + r, offsetY + artH - r, offsetY + artH - r };
    // Y 向下屏幕坐标系：0°=+X, -90°=-Y(上), -180°=-X(左), -270°=+Y(下)
    const double a0[4] = { 0.0, -90.0, -180.0, -270.0 };
    for (int c = 0; c < 4; ++c) {
        for (int s = 0; s <= segs; ++s) {
            const double rad = qDegreesToRadians(a0[c] - 90.0 * (double(s) / double(segs)));
            const QPointF pt(cx[c] + r * std::cos(rad), cy[c] + r * std::sin(rad));
            if (poly.isEmpty() || std::hypot(pt.x() - poly.last().x(), pt.y() - poly.last().y()) > 1e-4) {
                poly.append(pt);
            }
        }
    }
    if (poly.size() > 1 && std::hypot(poly.first().x() - poly.last().x(), poly.first().y() - poly.last().y()) < 1e-4) {
        poly.removeLast();
    }
    return poly;
}

// 沿着固定 X 求多边形外边缘与茎锚点（Y 向下）
static bool intersectPolyVertical(
    const QPolygonF& poly,
    double x,
    bool fromTop,
    double& outContactY,
    double& outStemY,
    double stemDepth)
{
    if (poly.size() < 3) return false;
    QVector<double> ys;
    const int n = poly.size();
    for (int i = 0; i < n; ++i) {
        const QPointF& a = poly[i];
        const QPointF& b = poly[(i + 1) % n];
        if ((a.x() <= x && b.x() > x) || (b.x() <= x && a.x() > x)) {
            const double t = (x - a.x()) / (b.x() - a.x());
            ys.append(a.y() + t * (b.y() - a.y()));
        }
    }
    if (ys.size() < 2) return false;
    std::sort(ys.begin(), ys.end());
    if (fromTop) {
        outContactY = ys.first();
        const double nextY = ys[1];
        outStemY = outContactY + qMin(stemDepth, qMax(1.0, (nextY - outContactY) * 0.65));
    } else {
        outContactY = ys.last();
        const double prevY = ys[ys.size() - 2];
        outStemY = outContactY - qMin(stemDepth, qMax(1.0, (outContactY - prevY) * 0.65));
    }
    return true;
}

static bool intersectPolyHorizontal(
    const QPolygonF& poly,
    double y,
    bool fromLeft,
    double& outContactX,
    double& outStemX,
    double stemDepth)
{
    if (poly.size() < 3) return false;
    QVector<double> xs;
    const int n = poly.size();
    for (int i = 0; i < n; ++i) {
        const QPointF& a = poly[i];
        const QPointF& b = poly[(i + 1) % n];
        if ((a.y() <= y && b.y() > y) || (b.y() <= y && a.y() > y)) {
            const double t = (y - a.y()) / (b.y() - a.y());
            xs.append(a.x() + t * (b.x() - a.x()));
        }
    }
    if (xs.size() < 2) return false;
    std::sort(xs.begin(), xs.end());
    if (fromLeft) {
        outContactX = xs.first();
        const double nextX = xs[1];
        outStemX = outContactX + qMin(stemDepth, qMax(1.0, (nextX - outContactX) * 0.65));
    } else {
        outContactX = xs.last();
        const double prevX = xs[xs.size() - 2];
        outStemX = outContactX - qMin(stemDepth, qMax(1.0, (outContactX - prevX) * 0.65));
    }
    return true;
}

} // namespace

int computeMaxSlotLengthPct(const BoardShapeConfig& cfg, const QSize& artSize) {
    const double w = (artSize.isValid() && artSize.width() > 0) ? double(artSize.width()) : 1000.0;
    const double h = (artSize.isValid() && artSize.height() > 0) ? double(artSize.height()) : 1000.0;
    const double shortSide = qMin(w, h);
    const double cornerR = qBound(0.0, (qBound(0, cfg.cornerRadiusPct, 50) / 100.0) * shortSide, shortSide * 0.5);
    const double holeR = qMax(1.5, (qBound(2, cfg.holeDiameterPct, 25) / 200.0) * shortSide);
    const double ringW = cfg.holeMetalRing ? qMax(1.0, (qBound(1, cfg.holeRingWidthPct, 10) / 100.0) * shortSide) : 0.0;
    const AttachEdge edge = resolveAttachEdge(cfg);
    const bool slotVertical = cfg.holeExternalTab
        ? (edge == EdgeLeft || edge == EdgeRight)
        : (cfg.holePreset == BoardShapeConfig::LeftCenter || cfg.holePreset == BoardShapeConfig::RightCenter);
    const double minSlotLen = 2.0 * holeR + qMax(2.0, 0.02 * shortSide);
    const int minPct = qMax(6, int(std::ceil(minSlotLen / shortSide * 100.0)));

    if (cfg.holeExternalTab) {
        const double outerMargin = qMax((cfg.holeMetalRing ? ringW : 0.0) + qMax(2.0, 0.025 * shortSide), holeR * 0.55);
        const double tabOuterR = holeR + outerMargin;
        const double edgeLen = slotVertical ? h : w;
        const double endPad = qMax(4.0, 0.03 * shortSide);
        const double maxTotalByEdge = qMax(0.0, edgeLen - 2.0 * endPad);
        double maxTabOuterW = maxTotalByEdge;
        if (!cfg.hasCustomOutline()) {
            const double flatLen = qMax(0.0, edgeLen - 2.0 * cornerR);
            const double minReasonableTab = qMin(maxTotalByEdge, 2.0 * tabOuterR + 2.0 * holeR + qMax(0.06 * shortSide, 4.0));
            maxTabOuterW = qMax(flatLen, minReasonableTab);
        }
        const double maxSlotLen = qMax(minSlotLen, maxTabOuterW - 2.0 * (tabOuterR - holeR));
        return qBound(minPct, int(std::floor(maxSlotLen / shortSide * 100.0)), 300);
    }

    // 内置长条开槽：根据圆角半径与安全壁厚精确二分求解当前位置最大半跨
    const double minWall = holeR + qMax(ringW, 0.025 * shortSide);
    if (cfg.hasCustomOutline()) {
        const double edgeLen = slotVertical ? h : w;
        const double maxSlotLen = qMax(minSlotLen, edgeLen - 2.0 * minWall);
        return qBound(minPct, int(std::floor(maxSlotLen / shortSide * 100.0)), 300);
    }

    const double margin = qBound(holeR + 2.0, holeR + ringW + 0.035 * shortSide, shortSide * 0.44);
    double perpPos = slotVertical ? (w * 0.5) : (h * 0.5);
    switch (cfg.holePreset) {
    case BoardShapeConfig::TopCenter:
    case BoardShapeConfig::TopLeft:
    case BoardShapeConfig::TopRight:
        perpPos = margin; break;
    case BoardShapeConfig::BottomCenter:
    case BoardShapeConfig::BottomLeft:
    case BoardShapeConfig::BottomRight:
        perpPos = h - margin; break;
    case BoardShapeConfig::LeftCenter:
        perpPos = margin; break;
    case BoardShapeConfig::RightCenter:
        perpPos = w - margin; break;
    default:
        perpPos = slotVertical
            ? qBound(minWall, (qBound(0, cfg.holePosXPct, 100) / 100.0) * w, w - minWall)
            : qBound(minWall, (qBound(0, cfg.holePosYPct, 100) / 100.0) * h, h - minWall);
        break;
    }

    const double centerAlong = slotVertical ? (h * 0.5) : (w * 0.5);
    double lo = 0.0;
    double hi = qMax(0.0, centerAlong - minWall);
    for (int it = 0; it < 20; ++it) {
        const double mid = 0.5 * (lo + hi);
        const double px = slotVertical ? perpPos : (centerAlong + mid);
        const double py = slotVertical ? (centerAlong + mid) : perpPos;
        if (-roundedRectSdf(px, py, w, h, cornerR) >= minWall) lo = mid;
        else hi = mid;
    }
    const double maxSlotLen = qMax(minSlotLen, 2.0 * lo + 2.0 * holeR);
    return qBound(minPct, int(std::floor(maxSlotLen / shortSide * 100.0)), 300);
}

namespace {

static QPolygonF buildExternalTabPolygon(
    const PixelGeometry& g,
    const BoardShapeConfig& cfg,
    int segsPerQuarter = 12)
{
    const double cx = g.holeCenter.x();
    const double cy = g.holeCenter.y();
    const double R = g.tabOuterRadius;
    const double hs = g.slotHalfSpan;
    const double sx = g.tabStemAnchor.x();
    const double sy = g.tabStemAnchor.y();

    const double artW = double(g.artWidth);
    const double artH = double(g.artHeight);
    const double cornerR = qBound(0.0, g.cornerRadius, qMin(artW, artH) * 0.5);
    const double overlap = qMax(R * 0.30, 5.0);

    // 计算圆角矩形外缘在指定画布 X/Y 处的精确贴合点，避免大圆角上长出方形下垂“肩翼”
    auto topEdgeYAt = [&](double canvasX) -> double {
        const double x = qBound(0.0, canvasX - double(g.padLeft), artW);
        if (cfg.hasCustomOutline() || cornerR <= 0.25) return double(g.padTop);
        if (x < cornerR) {
            const double dx = cornerR - x;
            return double(g.padTop) + cornerR - std::sqrt(qMax(0.0, cornerR * cornerR - dx * dx));
        }
        if (x > artW - cornerR) {
            const double dx = x - (artW - cornerR);
            return double(g.padTop) + cornerR - std::sqrt(qMax(0.0, cornerR * cornerR - dx * dx));
        }
        return double(g.padTop);
    };
    auto botEdgeYAt = [&](double canvasX) -> double {
        return double(g.padTop) + artH - (topEdgeYAt(canvasX) - double(g.padTop));
    };
    auto leftEdgeXAt = [&](double canvasY) -> double {
        const double y = qBound(0.0, canvasY - double(g.padTop), artH);
        if (cfg.hasCustomOutline() || cornerR <= 0.25) return double(g.padLeft);
        if (y < cornerR) {
            const double dy = cornerR - y;
            return double(g.padLeft) + cornerR - std::sqrt(qMax(0.0, cornerR * cornerR - dy * dy));
        }
        if (y > artH - cornerR) {
            const double dy = y - (artH - cornerR);
            return double(g.padLeft) + cornerR - std::sqrt(qMax(0.0, cornerR * cornerR - dy * dy));
        }
        return double(g.padLeft);
    };
    auto rightEdgeXAt = [&](double canvasY) -> double {
        return double(g.padLeft) + artW - (leftEdgeXAt(canvasY) - double(g.padLeft));
    };

    QPolygonF poly;
    if (!g.slotVertical) {
        const double lx = cx - hs;
        const double rx = cx + hs;
        const bool isTop = (cy < sy);
        if (isTop) {
            const double baseL = cfg.hasCustomOutline() ? sy : qMin(double(g.padTop) + artH * 0.5, topEdgeYAt(lx - R) + overlap);
            const double baseR = cfg.hasCustomOutline() ? sy : qMin(double(g.padTop) + artH * 0.5, topEdgeYAt(rx + R) + overlap);
            const double baseC = cfg.hasCustomOutline() ? sy : qMin(double(g.padTop) + artH * 0.5, topEdgeYAt(cx) + overlap);
            poly.append(QPointF(lx - R, baseL));
            for (int i = 0; i <= segsPerQuarter; ++i) {
                const double a = M_PI + (M_PI * 0.5) * (double(i) / double(segsPerQuarter));
                poly.append(QPointF(lx + R * std::cos(a), cy + R * std::sin(a)));
            }
            for (int i = 0; i <= segsPerQuarter; ++i) {
                const double a = 1.5 * M_PI + (M_PI * 0.5) * (double(i) / double(segsPerQuarter));
                poly.append(QPointF(rx + R * std::cos(a), cy + R * std::sin(a)));
            }
            poly.append(QPointF(rx + R, baseR));
            poly.append(QPointF(cx, baseC));
        } else {
            const double baseR = cfg.hasCustomOutline() ? sy : qMax(double(g.padTop) + artH * 0.5, botEdgeYAt(rx + R) - overlap);
            const double baseL = cfg.hasCustomOutline() ? sy : qMax(double(g.padTop) + artH * 0.5, botEdgeYAt(lx - R) - overlap);
            const double baseC = cfg.hasCustomOutline() ? sy : qMax(double(g.padTop) + artH * 0.5, botEdgeYAt(cx) - overlap);
            poly.append(QPointF(rx + R, baseR));
            for (int i = 0; i <= segsPerQuarter; ++i) {
                const double a = 0.0 + (M_PI * 0.5) * (double(i) / double(segsPerQuarter));
                poly.append(QPointF(rx + R * std::cos(a), cy + R * std::sin(a)));
            }
            for (int i = 0; i <= segsPerQuarter; ++i) {
                const double a = (M_PI * 0.5) + (M_PI * 0.5) * (double(i) / double(segsPerQuarter));
                poly.append(QPointF(lx + R * std::cos(a), cy + R * std::sin(a)));
            }
            poly.append(QPointF(lx - R, baseL));
            poly.append(QPointF(cx, baseC));
        }
    } else {
        const double ty = cy - hs;
        const double by = cy + hs;
        const bool isLeft = (cx < sx);
        if (isLeft) {
            const double baseB = cfg.hasCustomOutline() ? sx : qMin(double(g.padLeft) + artW * 0.5, leftEdgeXAt(by + R) + overlap);
            const double baseT = cfg.hasCustomOutline() ? sx : qMin(double(g.padLeft) + artW * 0.5, leftEdgeXAt(ty - R) + overlap);
            const double baseC = cfg.hasCustomOutline() ? sx : qMin(double(g.padLeft) + artW * 0.5, leftEdgeXAt(cy) + overlap);
            poly.append(QPointF(baseB, by + R));
            for (int i = 0; i <= segsPerQuarter; ++i) {
                const double a = (M_PI * 0.5) + (M_PI * 0.5) * (double(i) / double(segsPerQuarter));
                poly.append(QPointF(cx + R * std::cos(a), by + R * std::sin(a)));
            }
            for (int i = 0; i <= segsPerQuarter; ++i) {
                const double a = M_PI + (M_PI * 0.5) * (double(i) / double(segsPerQuarter));
                poly.append(QPointF(cx + R * std::cos(a), ty + R * std::sin(a)));
            }
            poly.append(QPointF(baseT, ty - R));
            poly.append(QPointF(baseC, cy));
        } else {
            const double baseT = cfg.hasCustomOutline() ? sx : qMax(double(g.padLeft) + artW * 0.5, rightEdgeXAt(ty - R) - overlap);
            const double baseB = cfg.hasCustomOutline() ? sx : qMax(double(g.padLeft) + artW * 0.5, rightEdgeXAt(by + R) - overlap);
            const double baseC = cfg.hasCustomOutline() ? sx : qMax(double(g.padLeft) + artW * 0.5, rightEdgeXAt(cy) - overlap);
            poly.append(QPointF(baseT, ty - R));
            for (int i = 0; i <= segsPerQuarter; ++i) {
                const double a = -M_PI * 0.5 + (M_PI * 0.5) * (double(i) / double(segsPerQuarter));
                poly.append(QPointF(cx + R * std::cos(a), ty + R * std::sin(a)));
            }
            for (int i = 0; i <= segsPerQuarter; ++i) {
                const double a = 0.0 + (M_PI * 0.5) * (double(i) / double(segsPerQuarter));
                poly.append(QPointF(cx + R * std::cos(a), by + R * std::sin(a)));
            }
            poly.append(QPointF(baseB, by + R));
            poly.append(QPointF(baseC, cy));
        }
    }

    QPolygonF cleaned;
    cleaned.reserve(poly.size());
    for (const QPointF& pt : poly) {
        if (cleaned.isEmpty() || std::hypot(pt.x() - cleaned.last().x(), pt.y() - cleaned.last().y()) > 1e-3) {
            cleaned.append(pt);
        }
    }
    if (cleaned.size() > 1 && std::hypot(cleaned.first().x() - cleaned.last().x(), cleaned.first().y() - cleaned.last().y()) < 1e-3) {
        cleaned.removeLast();
    }
    return cleaned;
}

} // namespace

void computePresetHolePercent(
    const BoardShapeConfig& cfg,
    const QSize& refSize,
    int& outXPct,
    int& outYPct)
{
    const double w = (refSize.isValid() && refSize.width() > 0) ? double(refSize.width()) : 1000.0;
    const double h = (refSize.isValid() && refSize.height() > 0) ? double(refSize.height()) : 1000.0;
    const double shortSide = qMin(w, h);
    const double cornerR = (qBound(0, cfg.cornerRadiusPct, 50) / 100.0) * shortSide;
    const double holeR = (qBound(2, cfg.holeDiameterPct, 25) / 200.0) * shortSide;
    const double ringW = cfg.holeMetalRing ? ((qBound(1, cfg.holeRingWidthPct, 10) / 100.0) * shortSide) : 0.0;
    const int maxSlotPct = computeMaxSlotLengthPct(cfg, refSize);
    const double slotHalf = (cfg.holeShape == BoardShapeConfig::Slot)
        ? qMax(0.0, (qBound(6, cfg.holeSlotLengthPct, maxSlotPct) / 200.0) * shortSide - holeR)
        : 0.0;

    // 保证孔/开槽及包边环距离外板边留出安全实体壁厚
    const double edgeWall = holeR + ringW + 0.035 * shortSide;
    const double margin = qBound(holeR + 2.0, edgeWall, shortSide * 0.44);
    const double cornerDist = qBound(margin, 0.2929 * cornerR + 0.78 * edgeWall, shortSide * 0.44);
    const double cornerDistX = qBound(cornerDist, cornerDist + slotHalf, w * 0.45);

    double cx = w * 0.5;
    double cy = margin;

    switch (cfg.holePreset) {
    case BoardShapeConfig::TopCenter:
        cx = w * 0.5; cy = margin; break;
    case BoardShapeConfig::TopLeft:
        cx = cornerDistX; cy = cornerDist; break;
    case BoardShapeConfig::TopRight:
        cx = w - cornerDistX; cy = cornerDist; break;
    case BoardShapeConfig::LeftCenter:
        cx = margin; cy = h * 0.5; break;
    case BoardShapeConfig::RightCenter:
        cx = w - margin; cy = h * 0.5; break;
    case BoardShapeConfig::BottomCenter:
        cx = w * 0.5; cy = h - margin; break;
    case BoardShapeConfig::BottomLeft:
        cx = cornerDistX; cy = h - cornerDist; break;
    case BoardShapeConfig::BottomRight:
        cx = w - cornerDistX; cy = h - cornerDist; break;
    default:
        outXPct = qBound(0, cfg.holePosXPct, 100);
        outYPct = qBound(0, cfg.holePosYPct, 100);
        return;
    }

    outXPct = qBound(1, int(std::round(cx / w * 100.0)), 99);
    outYPct = qBound(1, int(std::round(cy / h * 100.0)), 99);
}

// 自定义多边形轮廓下的孔位校验：圆孔或长条圆角槽（连同金属包边环）必须整体位于多边形内部，
// 且外缘到每条板边的距离不小于实体壁厚。任一条不满足即视为越界，后续所有导出/预览都按无孔处理。
static double pointSegmentDistance(double px, double py, double ax, double ay, double bx, double by)
{
    const double dx = bx - ax;
    const double dy = by - ay;
    const double l2 = dx * dx + dy * dy;
    double t = 0.0;
    if (l2 > 1e-12) t = qBound(0.0, ((px - ax) * dx + (py - ay) * dy) / l2, 1.0);
    return std::hypot(px - (ax + t * dx), py - (ay + t * dy));
}

// 两条线段的最短距离：相交时为 0，否则取四个端点到对方线段距离的最小值。
static double segmentDistance(double ax, double ay, double bx, double by,
                              double cx, double cy, double dx, double dy)
{
    auto orient = [](double px, double py, double qx, double qy, double rx, double ry) {
        return (qx - px) * (ry - py) - (qy - py) * (rx - px);
    };
    const double o1 = orient(ax, ay, bx, by, cx, cy);
    const double o2 = orient(ax, ay, bx, by, dx, dy);
    const double o3 = orient(cx, cy, dx, dy, ax, ay);
    const double o4 = orient(cx, cy, dx, dy, bx, by);
    if (((o1 > 0.0 && o2 < 0.0) || (o1 < 0.0 && o2 > 0.0))
        && ((o3 > 0.0 && o4 < 0.0) || (o3 < 0.0 && o4 > 0.0))) {
        return 0.0;
    }
    return qMin(qMin(pointSegmentDistance(ax, ay, cx, cy, dx, dy),
                     pointSegmentDistance(bx, by, cx, cy, dx, dy)),
                qMin(pointSegmentDistance(cx, cy, ax, ay, bx, by),
                     pointSegmentDistance(dx, dy, ax, ay, bx, by)));
}

static bool holeInsideCustomOutline(const BoardShapeConfig& cfg, const PixelGeometry& g, bool mirrorX)
{
    const QVector<QPointF>& poly = cfg.customOutlineNorm;
    if (poly.size() < 3 || g.width <= 0 || g.height <= 0) return false;
    const double w = double(g.width);
    const double h = double(g.height);
    auto px = [&](const QPointF& p) { return (mirrorX ? 1.0 - p.x() : p.x()) * w; };
    auto py = [&](const QPointF& p) { return p.y() * h; };
    auto pointInside = [&](double x, double y) {
        bool inside = false;
        for (int i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
            const double xi = px(poly[i]), yi = py(poly[i]);
            const double xj = px(poly[j]), yj = py(poly[j]);
            if (((yi > y) != (yj > y)) && (x < (xj - xi) * (y - yi) / (yj - yi) + xi))
                inside = !inside;
        }
        return inside;
    };

    // 圆孔：中心线退化为一点；长条圆角槽：中心线是沿槽方向、半长为 slotHalfSpan 的线段。
    const double halfSpan = qMax(0.0, g.slotHalfSpan);
    const double ox = g.slotVertical ? 0.0 : halfSpan;
    const double oy = g.slotVertical ? halfSpan : 0.0;
    const double x0 = g.holeCenter.x() - ox, y0 = g.holeCenter.y() - oy;
    const double x1 = g.holeCenter.x() + ox, y1 = g.holeCenter.y() + oy;
    if (!pointInside(x0, y0) || !pointInside(x1, y1)) return false;

    const double radius = g.metalRing ? g.ringOuterRadius : g.holeRadius;
    const double wall = qMax(1.0, qMin(w, h) * 0.004);
    for (int i = 0; i < poly.size(); ++i) {
        const QPointF& a = poly[i];
        const QPointF& b = poly[(i + 1) % poly.size()];
        if (segmentDistance(x0, y0, x1, y1, px(a), py(a), px(b), py(b)) < radius + wall)
            return false;
    }
    return true;
}

PixelGeometry resolvePixelGeometry(
    const BoardShapeConfig& cfg,
    const QSize& artSize,
    bool mirrorX)
{
    PixelGeometry g;
    g.artWidth = artSize.width();
    g.artHeight = artSize.height();
    g.width = g.artWidth;
    g.height = g.artHeight;
    if (g.artWidth <= 0 || g.artHeight <= 0) return g;

    const double w = double(g.artWidth);
    const double h = double(g.artHeight);
    const double shortSide = qMin(w, h);
    g.cornerRadius = (qBound(0, cfg.cornerRadiusPct, 50) / 100.0) * shortSide;
    g.holeEnabled = cfg.holeEnabled;
    g.holeShape = cfg.holeShape;
    g.holeExternalTab = cfg.holeEnabled && cfg.holeExternalTab;

    if (!g.holeEnabled) return g;

    g.holeRadius = qMax(1.5, (qBound(2, cfg.holeDiameterPct, 25) / 200.0) * shortSide);
    g.metalRing = cfg.holeMetalRing;
    const double ringW = g.metalRing ? qMax(1.0, (qBound(1, cfg.holeRingWidthPct, 10) / 100.0) * shortSide) : 0.0;
    g.ringOuterRadius = g.holeRadius + ringW;
    const int maxSlotPct = computeMaxSlotLengthPct(cfg, artSize);
    g.slotHalfSpan = (g.holeShape == BoardShapeConfig::Slot)
        ? qMax(0.0, (qBound(6, cfg.holeSlotLengthPct, maxSlotPct) / 200.0) * shortSide - g.holeRadius)
        : 0.0;

    const AttachEdge edge = resolveAttachEdge(cfg);
    g.slotVertical = g.holeExternalTab
        ? (edge == EdgeLeft || edge == EdgeRight)
        : (cfg.holePreset == BoardShapeConfig::LeftCenter || cfg.holePreset == BoardShapeConfig::RightCenter);

    if (!g.holeExternalTab) {
        double xNorm = qBound(0, cfg.holePosXPct, 100) / 100.0;
        const double yNorm = qBound(0, cfg.holePosYPct, 100) / 100.0;
        if (mirrorX) xNorm = 1.0 - xNorm;

        const double padX = qMin((g.slotVertical ? g.holeRadius : (g.holeRadius + g.slotHalfSpan)) + 1.0, w * 0.48);
        const double padY = qMin((g.slotVertical ? (g.holeRadius + g.slotHalfSpan) : g.holeRadius) + 1.0, h * 0.48);
        double cx = qBound(padX, xNorm * w, w - padX);
        double cy = qBound(padY, yNorm * h, h - padY);

        if (!cfg.hasCustomOutline()) {
            const double minWall = g.holeRadius + qMax(1.0, shortSide * 0.004);
            const double sxOff = g.slotVertical ? 0.0 : g.slotHalfSpan;
            const double syOff = g.slotVertical ? g.slotHalfSpan : 0.0;
            auto safeMargin = [&](double px, double py) {
                const double m1 = -roundedRectSdf(px - sxOff, py - syOff, w, h, g.cornerRadius);
                const double m2 = -roundedRectSdf(px + sxOff, py + syOff, w, h, g.cornerRadius);
                return qMin(m1, m2);
            };
            if (safeMargin(cx, cy) < minWall) {
                const double hx = w * 0.5;
                const double hy = h * 0.5;
                const double vx = cx - hx;
                const double vy = cy - hy;
                double lo = 0.0, hi = 1.0;
                for (int it = 0; it < 18; ++it) {
                    const double mid = 0.5 * (lo + hi);
                    if (safeMargin(hx + vx * mid, hy + vy * mid) >= minWall) lo = mid;
                    else hi = mid;
                }
                cx = hx + vx * lo;
                cy = hy + vy * lo;
            }
        }
        g.holeCenter = QPointF(cx, cy);
        // 异形板框：孔 / 长条圆角槽（含包边环）必须整体落在多边形内并留足壁厚，否则统一按无孔处理，
        // 避免预览已裁掉、.eprj3 PAD / DXF CIRCLE 却仍输出板外钻孔。
        if (cfg.hasCustomOutline() && !holeInsideCustomOutline(cfg, g, mirrorX)) {
            g.holeEnabled = false;
        }
        return g;
    }

    // --- 外置挂耳模式（先在正面坐标系计算位置与扩边，再按 mirrorX 映射） ---
    const double outerMargin = qMax((g.metalRing ? ringW : 0.0) + qMax(2.0, 0.025 * shortSide), g.holeRadius * 0.55);
    g.tabOuterRadius = g.holeRadius + outerMargin;
    const double protrude = g.holeRadius + (g.metalRing ? ringW * 0.65 : 0.0) + qMax(2.0, 0.015 * shortSide);
    const double stemDepth = qMax(g.tabOuterRadius * 1.15, 0.06 * shortSide);
    const double halfExtX = g.slotVertical ? g.tabOuterRadius : (g.slotHalfSpan + g.tabOuterRadius);
    const double halfExtY = g.slotVertical ? (g.slotHalfSpan + g.tabOuterRadius) : g.tabOuterRadius;

    // 限制半跨，确保外置挂耳宽度不超过主板对应边长（与 computeMaxSlotLengthPct 保持 1:1 一致，绝不越界露出方形肩翼）
    const double endPad = qMax(4.0, 0.03 * shortSide);
    if (!g.slotVertical) {
        const double maxTotal = qMax(2.0 * g.tabOuterRadius, w - 2.0 * endPad);
        const double minReasonable = qMin(maxTotal, 2.0 * g.tabOuterRadius + 2.0 * g.holeRadius + qMax(0.06 * shortSide, 4.0));
        const double maxFlat = !cfg.hasCustomOutline()
            ? qMax(w - 2.0 * g.cornerRadius, minReasonable)
            : maxTotal;
        g.slotHalfSpan = qMin(g.slotHalfSpan, qMax(0.0, maxFlat * 0.5 - g.tabOuterRadius));
    } else {
        const double maxTotal = qMax(2.0 * g.tabOuterRadius, h - 2.0 * endPad);
        const double minReasonable = qMin(maxTotal, 2.0 * g.tabOuterRadius + 2.0 * g.holeRadius + qMax(0.06 * shortSide, 4.0));
        const double maxFlat = !cfg.hasCustomOutline()
            ? qMax(h - 2.0 * g.cornerRadius, minReasonable)
            : maxTotal;
        g.slotHalfSpan = qMin(g.slotHalfSpan, qMax(0.0, maxFlat * 0.5 - g.tabOuterRadius));
    }

    const QPolygonF frontMain = cfg.hasCustomOutline()
        ? buildMainOutlinePolygonInCanvas(cfg, w, h, 0.0, 0.0, false)
        : QPolygonF();

    double frontCx = w * 0.5;
    double frontCy = h * 0.5;
    double frontStemX = frontCx;
    double frontStemY = frontCy;

    const double minSpanX = qMin(w * 0.5, g.slotHalfSpan + g.tabOuterRadius);
    const double minSpanY = qMin(h * 0.5, g.slotHalfSpan + g.tabOuterRadius);
    const double safeFlatLeft = (!cfg.hasCustomOutline() && (w - 2.0 * g.cornerRadius) >= 2.0 * minSpanX)
        ? (g.cornerRadius + minSpanX)
        : minSpanX;
    const double safeFlatRight = (!cfg.hasCustomOutline() && (w - 2.0 * g.cornerRadius) >= 2.0 * minSpanX)
        ? (w - g.cornerRadius - minSpanX)
        : qMax(minSpanX, w - minSpanX);
    const double cornerOff = qBound(safeFlatLeft, g.cornerRadius * 0.5 + g.tabOuterRadius + 0.04 * shortSide, safeFlatRight);

    auto roundedTopContactY = [&](double x) -> double {
        const double r = qBound(0.0, g.cornerRadius, qMin(w, h) * 0.5);
        if (r <= 0.25) return 0.0;
        if (x < r) {
            const double dx = r - x;
            return r - std::sqrt(qMax(0.0, r * r - dx * dx));
        }
        if (x > w - r) {
            const double dx = x - (w - r);
            return r - std::sqrt(qMax(0.0, r * r - dx * dx));
        }
        return 0.0;
    };
    auto roundedLeftContactX = [&](double y) -> double {
        const double r = qBound(0.0, g.cornerRadius, qMin(w, h) * 0.5);
        if (r <= 0.25) return 0.0;
        if (y < r) {
            const double dy = r - y;
            return r - std::sqrt(qMax(0.0, r * r - dy * dy));
        }
        if (y > h - r) {
            const double dy = y - (h - r);
            return r - std::sqrt(qMax(0.0, r * r - dy * dy));
        }
        return 0.0;
    };

    if (edge == EdgeTop || edge == EdgeBottom) {
        if (cfg.holePreset == BoardShapeConfig::TopLeft || cfg.holePreset == BoardShapeConfig::BottomLeft) {
            frontCx = cornerOff;
        } else if (cfg.holePreset == BoardShapeConfig::TopRight || cfg.holePreset == BoardShapeConfig::BottomRight) {
            frontCx = w - cornerOff;
        } else if (cfg.holePreset == BoardShapeConfig::Custom) {
            frontCx = qBound(safeFlatLeft, (qBound(0, cfg.holePosXPct, 100) / 100.0) * w, safeFlatRight);
        } else {
            frontCx = w * 0.5;
        }
        frontStemX = frontCx;

        double contactY = (edge == EdgeTop) ? roundedTopContactY(frontCx) : (h - roundedTopContactY(frontCx));
        frontStemY = (edge == EdgeTop) ? qMin(h * 0.5, contactY + stemDepth) : qMax(h * 0.5, contactY - stemDepth);
        if (cfg.hasCustomOutline() && !frontMain.isEmpty()) {
            double cY = contactY, sY = frontStemY;
            if (intersectPolyVertical(frontMain, frontCx, edge == EdgeTop, cY, sY, stemDepth)) {
                contactY = cY;
                frontStemY = sY;
            }
        }
        frontCy = (edge == EdgeTop) ? (contactY - protrude) : (contactY + protrude);
    } else {
        if (cfg.holePreset == BoardShapeConfig::Custom) {
            frontCy = qBound(minSpanY, (qBound(0, cfg.holePosYPct, 100) / 100.0) * h, qMax(minSpanY, h - minSpanY));
        } else {
            frontCy = h * 0.5;
        }
        frontStemY = frontCy;

        double contactX = (edge == EdgeLeft) ? roundedLeftContactX(frontCy) : (w - roundedLeftContactX(frontCy));
        frontStemX = (edge == EdgeLeft) ? qMin(w * 0.5, contactX + stemDepth) : qMax(w * 0.5, contactX - stemDepth);
        if (cfg.hasCustomOutline() && !frontMain.isEmpty()) {
            double cX = contactX, sX = frontStemX;
            if (intersectPolyHorizontal(frontMain, frontCy, edge == EdgeLeft, cX, sX, stemDepth)) {
                contactX = cX;
                frontStemX = sX;
            }
        }
        frontCx = (edge == EdgeLeft) ? (contactX - protrude) : (contactX + protrude);
    }

    const double minTabX = frontCx - halfExtX - 3.0;
    const double maxTabX = frontCx + halfExtX + 3.0;
    const double minTabY = frontCy - halfExtY - 3.0;
    const double maxTabY = frontCy + halfExtY + 3.0;

    const int fPadL = qMax(0, int(std::ceil(-minTabX)));
    const int fPadT = qMax(0, int(std::ceil(-minTabY)));
    const int fPadR = qMax(0, int(std::ceil(maxTabX - w)));
    const int fPadB = qMax(0, int(std::ceil(maxTabY - h)));

    g.padTop = fPadT;
    g.padBottom = fPadB;
    g.padLeft = mirrorX ? fPadR : fPadL;
    g.padRight = mirrorX ? fPadL : fPadR;
    g.width = g.artWidth + g.padLeft + g.padRight;
    g.height = g.artHeight + g.padTop + g.padBottom;

    const double cx = (mirrorX ? (w - frontCx) : frontCx) + double(g.padLeft);
    const double cy = frontCy + double(g.padTop);
    const double sx = (mirrorX ? (w - frontStemX) : frontStemX) + double(g.padLeft);
    const double sy = frontStemY + double(g.padTop);
    g.holeCenter = QPointF(cx, cy);
    g.tabStemAnchor = QPointF(sx, sy);
    return g;
}

QPolygonF buildUnifiedOutlinePolygon(
    const BoardShapeConfig& cfg,
    const QSize& artSize,
    bool mirrorX)
{
    if (!artSize.isValid() || artSize.isEmpty()) return QPolygonF();
    const PixelGeometry g = resolvePixelGeometry(cfg, artSize, mirrorX);
    const QPolygonF mainPoly = buildMainOutlinePolygonInCanvas(
        cfg, double(g.artWidth), double(g.artHeight), double(g.padLeft), double(g.padTop), mirrorX);

    if (!g.holeExternalTab) return mainPoly;

    QPainterPath mainPath;
    mainPath.setFillRule(Qt::WindingFill);
    mainPath.addPolygon(mainPoly);
    mainPath.closeSubpath();

    QPainterPath tabPath;
    tabPath.setFillRule(Qt::WindingFill);
    tabPath.addPolygon(buildExternalTabPolygon(g, cfg, 12));
    tabPath.closeSubpath();

    const QPainterPath unified = mainPath.united(tabPath);
    const QList<QPolygonF> polys = unified.toSubpathPolygons();
    QPolygonF best;
    double bestScore = -1.0;
    for (const QPolygonF& p : polys) {
        const QRectF br = p.boundingRect();
        const double score = br.width() * br.height() + double(p.size());
        if (score > bestScore && p.size() >= 3) {
            bestScore = score;
            best = p;
        }
    }
    if (best.isEmpty()) best = mainPoly;

    QPolygonF cleaned;
    cleaned.reserve(best.size());
    for (const QPointF& pt : best) {
        if (cleaned.isEmpty() || std::hypot(pt.x() - cleaned.last().x(), pt.y() - cleaned.last().y()) > 1e-3) {
            cleaned.append(pt);
        }
    }
    if (cleaned.size() > 1 && std::hypot(cleaned.first().x() - cleaned.last().x(), cleaned.first().y() - cleaned.last().y()) < 1e-3) {
        cleaned.removeLast();
    }
    return cleaned;
}

QPolygonF buildHolePolygon(
    const PixelGeometry& g,
    int segs)
{
    QPolygonF poly;
    if (!g.holeEnabled || g.holeRadius <= 0.0) return poly;
    const double cx = g.holeCenter.x();
    const double cy = g.holeCenter.y();
    const double r = g.holeRadius;
    const double hs = g.slotHalfSpan;
    if (hs <= 1e-4) {
        poly.reserve(segs);
        for (int k = 0; k < segs; ++k) {
            const double a = 2.0 * M_PI * double(k) / double(segs);
            poly.append(QPointF(cx + r * std::cos(a), cy + r * std::sin(a)));
        }
        return poly;
    }

    const int halfSegs = qMax(8, segs / 2);
    poly.reserve(halfSegs * 2 + 2);
    if (!g.slotVertical) {
        const double lx = cx - hs;
        const double rx = cx + hs;
        for (int k = 0; k <= halfSegs; ++k) {
            const double a = -0.5 * M_PI + M_PI * (double(k) / double(halfSegs));
            poly.append(QPointF(rx + r * std::cos(a), cy + r * std::sin(a)));
        }
        for (int k = 0; k <= halfSegs; ++k) {
            const double a = 0.5 * M_PI + M_PI * (double(k) / double(halfSegs));
            poly.append(QPointF(lx + r * std::cos(a), cy + r * std::sin(a)));
        }
    } else {
        const double ty = cy - hs;
        const double by = cy + hs;
        for (int k = 0; k <= halfSegs; ++k) {
            const double a = 0.0 + M_PI * (double(k) / double(halfSegs));
            poly.append(QPointF(cx + r * std::cos(a), by + r * std::sin(a)));
        }
        for (int k = 0; k <= halfSegs; ++k) {
            const double a = M_PI + M_PI * (double(k) / double(halfSegs));
            poly.append(QPointF(cx + r * std::cos(a), ty + r * std::sin(a)));
        }
    }
    QPolygonF cleaned;
    cleaned.reserve(poly.size());
    for (const QPointF& pt : poly) {
        if (cleaned.isEmpty() || std::hypot(pt.x() - cleaned.last().x(), pt.y() - cleaned.last().y()) > 1e-3) {
            cleaned.append(pt);
        }
    }
    if (cleaned.size() > 1 && std::hypot(cleaned.first().x() - cleaned.last().x(), cleaned.first().y() - cleaned.last().y()) < 1e-3) {
        cleaned.removeLast();
    }
    return cleaned;
}

void applyToRenderedLayers(
    const BoardShapeConfig& cfg,
    bool mirrorX,
    bool colorSilk,
    const QColor& metalColor,
    const QColor& bgColor,
    QImage& imgCopper,
    QImage& imgMask,
    QImage& imgSilk,
    QImage& imgBottom,
    QImage& imgComp,
    const QColor& tabFillColor)
{
    if (!cfg.isActive() || imgComp.isNull()) return;
    const QSize artSize = imgComp.size();
    if (artSize.isEmpty()) return;

    const PixelGeometry g = resolvePixelGeometry(cfg, artSize, mirrorX);
    const int w = g.width;
    const int h = g.height;
    if (w <= 0 || h <= 0) return;

    const QRgb metalRgb = metalColor.rgb();
    const QRgb bgRgb = bgColor.rgb();
    const QRgb tabRgb = tabFillColor.isValid() ? tabFillColor.rgb() : bgRgb;
    const QRgb silkEmpty = colorSilk ? 0x00000000u : 0xFF000000u;

    if (g.holeExternalTab) {
        auto padIfValid = [&](QImage& img, QRgb fill, QImage::Format fmt) {
            if (!img.isNull() && img.size() == artSize) {
                img = padImageWithMargins(img, g.padLeft, g.padTop, g.padRight, g.padBottom, fill, fmt);
            }
        };
        padIfValid(imgCopper, 0xFF000000u, QImage::Format_RGB32);
        padIfValid(imgMask,   0xFF000000u, QImage::Format_RGB32);
        padIfValid(imgSilk,   silkEmpty,   colorSilk ? QImage::Format_ARGB32 : QImage::Format_RGB32);
        padIfValid(imgBottom, 0xFF000000u, QImage::Format_RGB32);
        imgComp = padImageWithMargins(imgComp, g.padLeft, g.padTop, g.padRight, g.padBottom, tabRgb, QImage::Format_RGB32);
    }

    const bool hasCopper = !imgCopper.isNull() && imgCopper.width() == w && imgCopper.height() == h;
    const bool hasMask   = !imgMask.isNull()   && imgMask.width() == w   && imgMask.height() == h;
    const bool hasBottom = !imgBottom.isNull() && imgBottom.width() == w && imgBottom.height() == h;

    // 彩色丝印在启用圆角或开孔时升级为 ARGB32，以便将板外圆角及孔内输出为透明通道
    if (colorSilk && !imgSilk.isNull() && imgSilk.format() != QImage::Format_ARGB32) {
        imgSilk = imgSilk.convertToFormat(QImage::Format_ARGB32);
    }
    const bool hasSilk = !imgSilk.isNull() && imgSilk.width() == w && imgSilk.height() == h;

    const bool useUnifiedPoly = cfg.hasCustomOutline() || g.holeExternalTab;
    const bool checkCorners = !useUnifiedPoly && (g.cornerRadius > 0.25);

    QImage insideMask;
    if (useUnifiedPoly) {
        insideMask = QImage(w, h, QImage::Format_Grayscale8);
        insideMask.fill(0);
        QPainter mp(&insideMask);
        mp.setRenderHint(QPainter::Antialiasing, false);
        mp.setPen(Qt::NoPen);
        mp.setBrush(Qt::white);
        mp.drawPath(buildOutlinePath(cfg, artSize, mirrorX));
        mp.end();
    }

    const double hcx = g.holeCenter.x();
    const double hcy = g.holeCenter.y();
    const double halfSpanX = g.slotVertical ? 0.0 : g.slotHalfSpan;
    const double halfSpanY = g.slotVertical ? g.slotHalfSpan : 0.0;

    for (int y = 0; y < h; ++y) {
        QRgb *lineC = hasCopper ? reinterpret_cast<QRgb*>(imgCopper.scanLine(y)) : nullptr;
        QRgb *lineM = hasMask   ? reinterpret_cast<QRgb*>(imgMask.scanLine(y))   : nullptr;
        QRgb *lineS = hasSilk   ? reinterpret_cast<QRgb*>(imgSilk.scanLine(y))   : nullptr;
        QRgb *lineB = hasBottom ? reinterpret_cast<QRgb*>(imgBottom.scanLine(y)) : nullptr;
        QRgb *lineP = reinterpret_cast<QRgb*>(imgComp.scanLine(y));
        const uchar *maskRow = useUnifiedPoly ? insideMask.constScanLine(y) : nullptr;

        const double py = double(y) + 0.5;
        const bool yNearCorner = checkCorners && (py < g.cornerRadius + 1.0 || py > double(h) - g.cornerRadius - 1.0);
        const bool yNearHole = g.holeEnabled && (std::abs(py - hcy) <= g.ringOuterRadius + halfSpanY + 1.5);
        if (!useUnifiedPoly && !yNearCorner && !yNearHole) continue;

        for (int x = 0; x < w; ++x) {
            const double px = double(x) + 0.5;

            if (useUnifiedPoly) {
                if (maskRow[x] < 128) {
                    if (lineC) lineC[x] = 0xFF000000u;
                    if (lineM) lineM[x] = 0xFF000000u;
                    if (lineS) lineS[x] = silkEmpty;
                    if (lineB) lineB[x] = 0xFF000000u;
                    lineP[x] = bgRgb;
                    continue;
                }
            } else if (yNearCorner && (px < g.cornerRadius + 1.0 || px > double(w) - g.cornerRadius - 1.0)) {
                const double sdf = roundedRectSdf(px, py, double(w), double(h), g.cornerRadius);
                if (sdf > 0.0) {
                    if (lineC) lineC[x] = 0xFF000000u;
                    if (lineM) lineM[x] = 0xFF000000u;
                    if (lineS) lineS[x] = silkEmpty;
                    if (lineB) lineB[x] = 0xFF000000u;
                    lineP[x] = bgRgb;
                    continue;
                }
            }

            if (yNearHole && (std::abs(px - hcx) <= g.ringOuterRadius + halfSpanX + 1.5)) {
                const double d = holeCenterDist(g, px, py);
                if (d < g.holeRadius) {
                    // 孔/槽内完全贯通：无铜、阻焊开窗（不盖油）、无丝印、底透光开窗
                    if (lineC) lineC[x] = 0xFF000000u;
                    if (lineM) lineM[x] = 0xFFFFFFFFu;
                    if (lineS) lineS[x] = silkEmpty;
                    if (lineB) lineB[x] = 0xFFFFFFFFu;
                    lineP[x] = bgRgb;
                } else if (g.metalRing && d <= g.ringOuterRadius) {
                    // PTH 金属包边环：铺铜 + 阻焊开窗露金属 + 清除环上丝印
                    if (lineC) lineC[x] = 0xFFFFFFFFu;
                    if (lineM) lineM[x] = 0xFFFFFFFFu;
                    if (lineS) lineS[x] = silkEmpty;
                    lineP[x] = metalRgb;
                }
            }
        }
    }
}

void applyToBacklitBackComposite(
    const BoardShapeConfig& cfg,
    const QColor& metalColor,
    const QColor& bgColor,
    QImage& backComposite,
    const QSize& rawArtSize,
    const QColor& tabFillColor)
{
    if (!cfg.isActive() || backComposite.isNull()) return;
    const QSize artSize = (rawArtSize.isValid() && !rawArtSize.isEmpty()) ? rawArtSize : backComposite.size();
    // 透光背面图本身已水平镜像，因此孔位同步水平镜像
    const PixelGeometry g = resolvePixelGeometry(cfg, artSize, true);
    const int w = g.width;
    const int h = g.height;
    if (w <= 0 || h <= 0) return;

    const QRgb metalRgb = metalColor.rgb();
    const QRgb bgRgb = bgColor.rgb();
    const QRgb tabRgb = tabFillColor.isValid() ? tabFillColor.rgb() : bgRgb;

    if (g.holeExternalTab && backComposite.size() == artSize) {
        backComposite = padImageWithMargins(backComposite, g.padLeft, g.padTop, g.padRight, g.padBottom, tabRgb, QImage::Format_RGB32);
    }
    if (backComposite.width() != w || backComposite.height() != h) return;

    const bool useUnifiedPoly = cfg.hasCustomOutline() || g.holeExternalTab;
    const bool checkCorners = !useUnifiedPoly && (g.cornerRadius > 0.25);

    QImage insideMask;
    if (useUnifiedPoly) {
        insideMask = QImage(w, h, QImage::Format_Grayscale8);
        insideMask.fill(0);
        QPainter mp(&insideMask);
        mp.setRenderHint(QPainter::Antialiasing, false);
        mp.setPen(Qt::NoPen);
        mp.setBrush(Qt::white);
        mp.drawPath(buildOutlinePath(cfg, artSize, true));
        mp.end();
    }

    const double hcx = g.holeCenter.x();
    const double hcy = g.holeCenter.y();
    const double halfSpanX = g.slotVertical ? 0.0 : g.slotHalfSpan;
    const double halfSpanY = g.slotVertical ? g.slotHalfSpan : 0.0;

    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb*>(backComposite.scanLine(y));
        const uchar *maskRow = useUnifiedPoly ? insideMask.constScanLine(y) : nullptr;
        const double py = double(y) + 0.5;
        const bool yNearCorner = checkCorners && (py < g.cornerRadius + 1.0 || py > double(h) - g.cornerRadius - 1.0);
        const bool yNearHole = g.holeEnabled && (std::abs(py - hcy) <= g.ringOuterRadius + halfSpanY + 1.5);
        if (!useUnifiedPoly && !yNearCorner && !yNearHole) continue;

        for (int x = 0; x < w; ++x) {
            const double px = double(x) + 0.5;
            if (useUnifiedPoly) {
                if (maskRow[x] < 128) {
                    line[x] = bgRgb;
                    continue;
                }
            } else if (yNearCorner && (px < g.cornerRadius + 1.0 || px > double(w) - g.cornerRadius - 1.0)) {
                if (roundedRectSdf(px, py, double(w), double(h), g.cornerRadius) > 0.0) {
                    line[x] = bgRgb;
                    continue;
                }
            }
            if (yNearHole && (std::abs(px - hcx) <= g.ringOuterRadius + halfSpanX + 1.5)) {
                const double d = holeCenterDist(g, px, py);
                if (d < g.holeRadius) {
                    line[x] = bgRgb;
                } else if (g.metalRing && d <= g.ringOuterRadius) {
                    line[x] = metalRgb;
                }
            }
        }
    }
}

void stamp3DMetalRing(
    const BoardShapeConfig& cfg,
    bool mirrorX,
    const QColor& metalColor,
    QImage& imgComp3D,
    const QSize& rawArtSize,
    const QColor& tabFillColor)
{
    if (!cfg.holeEnabled || imgComp3D.isNull()) return;
    if (!cfg.holeMetalRing && !cfg.holeExternalTab) return;

    const QSize artSize = (rawArtSize.isValid() && !rawArtSize.isEmpty()) ? rawArtSize : imgComp3D.size();
    const PixelGeometry g = resolvePixelGeometry(cfg, artSize, mirrorX);
    if (!g.holeEnabled) return;

    if (g.holeExternalTab && imgComp3D.size() == artSize) {
        const QRgb fillRgb = tabFillColor.isValid() ? tabFillColor.rgb() : QColor(40, 40, 44).rgb();
        imgComp3D = padImageWithMargins(imgComp3D, g.padLeft, g.padTop, g.padRight, g.padBottom, fillRgb, QImage::Format_RGB32);
    }

    if (!g.metalRing) return;
    const int w = imgComp3D.width();
    const int h = imgComp3D.height();
    if (w <= 0 || h <= 0) return;

    const QRgb metalRgb = metalColor.rgb();
    const double hcx = g.holeCenter.x();
    const double hcy = g.holeCenter.y();
    const double halfSpanX = g.slotVertical ? 0.0 : g.slotHalfSpan;
    const double halfSpanY = g.slotVertical ? g.slotHalfSpan : 0.0;
    const int minY = qMax(0, int(std::floor(hcy - g.ringOuterRadius - halfSpanY - 1.0)));
    const int maxY = qMin(h - 1, int(std::ceil(hcy + g.ringOuterRadius + halfSpanY + 1.0)));
    const int minX = qMax(0, int(std::floor(hcx - g.ringOuterRadius - halfSpanX - 1.0)));
    const int maxX = qMin(w - 1, int(std::ceil(hcx + g.ringOuterRadius + halfSpanX + 1.0)));

    for (int y = minY; y <= maxY; ++y) {
        QRgb *line = reinterpret_cast<QRgb*>(imgComp3D.scanLine(y));
        const double py = double(y) + 0.5;
        for (int x = minX; x <= maxX; ++x) {
            // 金属包边环与孔内（3D 几何已真实镂空）统一填金属色，保证孔/槽沿线性插值绝不产生深色杂边
            if (holeCenterDist(g, double(x) + 0.5, py) <= g.ringOuterRadius) {
                line[x] = metalRgb;
            }
        }
    }
}

void clipCompositeCutoutOnly(
    const BoardShapeConfig& cfg,
    bool mirrorX,
    const QColor& bgColor,
    QImage& imgComp,
    const QSize& rawArtSize)
{
    if (!cfg.isActive() || imgComp.isNull()) return;
    const QSize artSize = (rawArtSize.isValid() && !rawArtSize.isEmpty()) ? rawArtSize : imgComp.size();
    const PixelGeometry g = resolvePixelGeometry(cfg, artSize, mirrorX);
    const int w = imgComp.width();
    const int h = imgComp.height();
    if (w != g.width || h != g.height || w <= 0 || h <= 0) return;

    const QRgb bgRgb = bgColor.rgb();
    const double hcx = g.holeCenter.x();
    const double hcy = g.holeCenter.y();
    const double halfSpanX = g.slotVertical ? 0.0 : g.slotHalfSpan;
    const double halfSpanY = g.slotVertical ? g.slotHalfSpan : 0.0;
    const bool useUnifiedPoly = cfg.hasCustomOutline() || g.holeExternalTab;
    const bool checkCorners = !useUnifiedPoly && (g.cornerRadius > 0.25);

    QImage insideMask;
    if (useUnifiedPoly) {
        insideMask = QImage(w, h, QImage::Format_Grayscale8);
        insideMask.fill(0);
        QPainter mp(&insideMask);
        mp.setRenderHint(QPainter::Antialiasing, false);
        mp.setPen(Qt::NoPen);
        mp.setBrush(Qt::white);
        mp.drawPath(buildOutlinePath(cfg, artSize, mirrorX));
        mp.end();
    }

    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb*>(imgComp.scanLine(y));
        const uchar *maskRow = useUnifiedPoly ? insideMask.constScanLine(y) : nullptr;
        const double py = double(y) + 0.5;
        const bool yNearCorner = checkCorners && (py < g.cornerRadius + 1.0 || py > double(h) - g.cornerRadius - 1.0);
        const bool yNearHole = g.holeEnabled && (std::abs(py - hcy) <= g.holeRadius + halfSpanY + 1.5);
        if (!useUnifiedPoly && !yNearCorner && !yNearHole) continue;

        for (int x = 0; x < w; ++x) {
            const double px = double(x) + 0.5;
            if (useUnifiedPoly) {
                if (maskRow[x] < 128) {
                    line[x] = bgRgb;
                    continue;
                }
            } else if (yNearCorner && (px < g.cornerRadius + 1.0 || px > double(w) - g.cornerRadius - 1.0)) {
                if (roundedRectSdf(px, py, double(w), double(h), g.cornerRadius) > 0.0) {
                    line[x] = bgRgb;
                    continue;
                }
            }
            if (yNearHole && (std::abs(px - hcx) <= g.holeRadius + halfSpanX + 1.5)) {
                if (holeCenterDist(g, px, py) < g.holeRadius) {
                    line[x] = bgRgb;
                }
            }
        }
    }
}

QImage generateOutlineReferenceImage(
    const BoardShapeConfig& cfg,
    const QSize& artSize)
{
    if (!artSize.isValid() || artSize.isEmpty()) return QImage();
    const PixelGeometry g = resolvePixelGeometry(cfg, artSize, false);
    const QSize totalSize(g.width, g.height);

    QImage img(totalSize, QImage::Format_ARGB32);
    img.fill(Qt::transparent);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    const qreal strokeW = qBound<qreal>(1.5, qMin(totalSize.width(), totalSize.height()) / 320.0, 5.0);
    const qreal inset = strokeW * 0.5;

    // 边框线（品红，与嘉立创 EDA 边框层同色）
    p.setPen(QPen(QColor(235, 64, 210), strokeW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    if (cfg.hasCustomOutline() || g.holeExternalTab) {
        p.drawPath(buildOutlinePath(cfg, artSize, false));
    } else {
        const QRectF boardRect(inset, inset, totalSize.width() - strokeW, totalSize.height() - strokeW);
        const qreal r = qBound<qreal>(0.0, g.cornerRadius - inset, qMin(boardRect.width(), boardRect.height()) * 0.5);
        if (r > 0.5) p.drawRoundedRect(boardRect, r, r);
        else p.drawRect(boardRect);
    }

    // 钥匙链孔 / 长条圆角开槽轮廓与十字准星
    if (g.holeEnabled) {
        auto drawCapsule = [&](double rad) {
            if (g.slotHalfSpan <= 1e-4) {
                p.drawEllipse(g.holeCenter, rad, rad);
            } else {
                const double halfW = g.slotVertical ? rad : (g.slotHalfSpan + rad);
                const double halfH = g.slotVertical ? (g.slotHalfSpan + rad) : rad;
                p.drawRoundedRect(
                    QRectF(g.holeCenter.x() - halfW, g.holeCenter.y() - halfH, halfW * 2.0, halfH * 2.0),
                    rad, rad);
            }
        };

        p.setPen(QPen(QColor(235, 64, 210), strokeW));
        drawCapsule(g.holeRadius);

        if (g.metalRing) {
            p.setPen(QPen(QColor(240, 200, 90), qMax<qreal>(1.0, strokeW * 0.75), Qt::DashLine));
            drawCapsule(g.ringOuterRadius);
        }

        // 中心定位十字线
        const qreal cross = qMax<qreal>(6.0, g.holeRadius * 0.45);
        p.setPen(QPen(QColor(90, 220, 255), qMax<qreal>(1.0, strokeW * 0.6)));
        p.drawLine(QPointF(g.holeCenter.x() - cross, g.holeCenter.y()), QPointF(g.holeCenter.x() + cross, g.holeCenter.y()));
        p.drawLine(QPointF(g.holeCenter.x(), g.holeCenter.y() - cross), QPointF(g.holeCenter.x(), g.holeCenter.y() + cross));
    }

    // 保留极细四角基准点，便于在 EDA 中与图像层 1:1 核对边界
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(235, 64, 210));
    p.drawRect(QRectF(0, 0, 1, 1));
    p.drawRect(QRectF(totalSize.width() - 1, totalSize.height() - 1, 1, 1));
    p.end();
    return img;
}

bool exportOutlineDxf(
    const BoardShapeConfig& cfg,
    const QSize& artSize,
    const QString& filePath,
    double longEdgeMm)
{
    if (!artSize.isValid() || artSize.isEmpty() || filePath.isEmpty() || longEdgeMm <= 0.0) return false;

    const PixelGeometry g = resolvePixelGeometry(cfg, artSize, false);
    const double maxDim = double(qMax(g.artWidth, g.artHeight));
    const bool hasPhys = (cfg.physicalWidthMm > 0.5 && cfg.physicalHeightMm > 0.5);
    const double artW = hasPhys ? cfg.physicalWidthMm : (double(g.artWidth) * (longEdgeMm / maxDim));
    const double artH = hasPhys ? cfg.physicalHeightMm : (double(g.artHeight) * (longEdgeMm / maxDim));
    const double scaleX = artW / double(g.artWidth);
    const double scaleY = artH / double(g.artHeight);
    const double scale = 0.5 * (scaleX + scaleY);
    const double W = double(g.width) * scaleX;
    const double H = double(g.height) * scaleY;
    const double r = qBound(0.0, g.cornerRadius * scale, qMin(W, H) * 0.5);

    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) return false;

    QTextStream out(&file);
    out.setRealNumberNotation(QTextStream::FixedNotation);
    out.setRealNumberPrecision(4);

    auto writeLine = [&](double x1, double y1, double x2, double y2) {
        if (std::hypot(x2 - x1, y2 - y1) < 1e-4) return;
        out << "0\nLINE\n8\nBoardOutLine\n"
            << "10\n" << x1 << "\n20\n" << y1 << "\n30\n0.0\n"
            << "11\n" << x2 << "\n21\n" << y2 << "\n31\n0.0\n";
    };
    auto writeArc = [&](double cx, double cy, double rad, double startDeg, double endDeg) {
        if (rad < 1e-4) return;
        out << "0\nARC\n8\nBoardOutLine\n"
            << "10\n" << cx << "\n20\n" << cy << "\n30\n0.0\n"
            << "40\n" << rad << "\n50\n" << startDeg << "\n51\n" << endDeg << "\n";
    };
    auto writeCircle = [&](double cx, double cy, double rad) {
        if (rad < 1e-4) return;
        out << "0\nCIRCLE\n8\nBoardOutLine\n"
            << "10\n" << cx << "\n20\n" << cy << "\n30\n0.0\n"
            << "40\n" << rad << "\n";
    };

    // Standard AutoCAD R12 (AC1009) ASCII DXF — 100% compatible with EasyEDA / JLCPCB EDA / KiCad / Altium
    out << "0\nSECTION\n2\nHEADER\n"
        << "9\n$ACADVER\n1\nAC1009\n"
        << "9\n$INSUNITS\n70\n4\n"
        << "9\n$MEASUREMENT\n70\n1\n"
        << "0\nENDSEC\n";

    out << "0\nSECTION\n2\nTABLES\n"
        << "0\nTABLE\n2\nLAYER\n70\n1\n"
        << "0\nLAYER\n2\nBoardOutLine\n70\n0\n62\n6\n6\nCONTINUOUS\n"
        << "0\nENDTAB\n"
        << "0\nENDSEC\n";

    out << "0\nSECTION\n2\nENTITIES\n";

    if (cfg.hasCustomOutline() || g.holeExternalTab) {
        const QPolygonF unified = buildUnifiedOutlinePolygon(cfg, artSize, false);
        const int n = unified.size();
        for (int i = 0; i < n; ++i) {
            const QPointF& a = unified[i];
            const QPointF& b = unified[(i + 1) % n];
            writeLine(a.x() * scaleX, H - a.y() * scaleY, b.x() * scaleX, H - b.y() * scaleY);
        }
    } else if (r > 1e-4) {
        // 闭合圆角矩形（DXF Y 轴朝上，原点位于左下角）
        writeLine(r,     H,     W - r, H);     // Top
        writeArc(W - r,  H - r, r, 0.0,   90.0);  // Top-Right
        writeLine(W,     H - r, W,     r);     // Right
        writeArc(W - r,  r,     r, 270.0, 360.0); // Bottom-Right
        writeLine(W - r, 0.0,   r,     0.0);   // Bottom
        writeArc(r,      r,     r, 180.0, 270.0); // Bottom-Left
        writeLine(0.0,   r,     0.0,   H - r); // Left
        writeArc(r,      H - r, r, 90.0,  180.0); // Top-Left
    } else {
        writeLine(0.0, 0.0, W,   0.0);
        writeLine(W,   0.0, W,   H);
        writeLine(W,   H,   0.0, H);
        writeLine(0.0, H,   0.0, 0.0);
    }

    if (g.holeEnabled) {
        // DXF Y 轴朝上，将图像 Y 坐标翻转：y_dxf = H - y_img * scale
        const double hx = g.holeCenter.x() * scaleX;
        const double hy = H - g.holeCenter.y() * scaleY;
        const double hr = g.holeRadius * scale;
        const double hs = g.slotHalfSpan * scale;
        if (hs > 1e-4) {
            if (!g.slotVertical) {
                writeLine(hx - hs, hy + hr, hx + hs, hy + hr);
                writeLine(hx - hs, hy - hr, hx + hs, hy - hr);
                writeArc(hx - hs, hy, hr, 90.0, 270.0);
                writeArc(hx + hs, hy, hr, 270.0, 90.0);
            } else {
                writeLine(hx - hr, hy - hs, hx - hr, hy + hs);
                writeLine(hx + hr, hy - hs, hx + hr, hy + hs);
                writeArc(hx, hy - hs, hr, 180.0, 360.0);
                writeArc(hx, hy + hs, hr, 0.0, 180.0);
            }
        } else {
            writeCircle(hx, hy, hr);
        }
    }

    out << "0\nENDSEC\n0\nEOF\n";
    out.flush();
    return file.commit();
}

QPainterPath buildOutlinePath(const BoardShapeConfig& cfg, const QSize& artSize, bool mirrorX)
{
    QPainterPath path;
    if (!artSize.isValid() || artSize.isEmpty()) return path;
    const PixelGeometry g = resolvePixelGeometry(cfg, artSize, mirrorX);
    if (cfg.hasCustomOutline() || g.holeExternalTab) {
        path.addPolygon(buildUnifiedOutlinePolygon(cfg, artSize, mirrorX));
        path.closeSubpath();
        return path;
    }
    const double w = double(g.width);
    const double h = double(g.height);
    if (g.cornerRadius > 0.25) {
        path.addRoundedRect(QRectF(0.0, 0.0, w, h), g.cornerRadius, g.cornerRadius);
    } else {
        path.addRect(QRectF(0.0, 0.0, w, h));
    }
    return path;
}

DxfOutlineResult parseDxfOutline(const QString& dxfFilePath)
{
    DxfOutlineResult res;
    QFile file(dxfFilePath);

    // F14：无上限解析会让超大/恶意 DXF 撑爆内存并长时间占用 UI 线程。
    // 板框轮廓文件正常远小于此上限；超限直接拒绝并给出明确原因。
    constexpr qint64 kMaxDxfBytes = 64LL * 1024 * 1024;
    constexpr int kMaxDxfPairs = 2000000;
    if (QFileInfo(dxfFilePath).size() > kMaxDxfBytes) {
        res.error = QStringLiteral("DXF 文件过大（超过 64 MB），已拒绝解析。");
        return res;
    }

    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        res.error = QStringLiteral("无法打开 DXF 文件：%1").arg(dxfFilePath);
        return res;
    }

    QTextStream in(&file);
    QVector<QPair<int, QString>> pairs;
    pairs.reserve(4096);
    while (!in.atEnd()) {
        bool okCode = false;
        const QString codeLine = in.readLine().trimmed();
        if (codeLine.isEmpty() && in.atEnd()) break;
        const int code = codeLine.toInt(&okCode);
        if (!okCode) continue;
        if (in.atEnd()) break;
        const QString valLine = in.readLine().trimmed();
        pairs.append({code, valLine});
        if (pairs.size() > kMaxDxfPairs) {
            file.close();
            res.error = QStringLiteral("DXF 实体数量过多（超过 %1 组），已拒绝解析。").arg(kMaxDxfPairs);
            return res;
        }
    }
    file.close();

    // 1. 解析单位 $INSUNITS（默认按毫米 4）
    double unitToMm = 1.0;
    bool inHeader = false;
    bool inEntities = false;
    QString lastHeaderVar;
    for (int i = 0; i < pairs.size(); ++i) {
        const int c = pairs[i].first;
        const QString& v = pairs[i].second;
        if (c == 0 && v == QLatin1String("SECTION") && i + 1 < pairs.size() && pairs[i + 1].first == 2) {
            inHeader = (pairs[i + 1].second == QLatin1String("HEADER"));
            inEntities = (pairs[i + 1].second == QLatin1String("ENTITIES"));
        } else if (c == 0 && v == QLatin1String("ENDSEC")) {
            inHeader = false;
            inEntities = false;
        } else if (inHeader) {
            if (c == 9) {
                lastHeaderVar = v;
            } else if (lastHeaderVar == QLatin1String("$INSUNITS") && c == 70) {
                const int u = v.toInt();
                if (u == 1) unitToMm = 25.4;       // inches
                else if (u == 2) unitToMm = 304.8; // feet
                else if (u == 5) unitToMm = 10.0;  // cm
                else if (u == 6) unitToMm = 1000.0;// m
                else if (u == 8) unitToMm = 0.0254;// mil
                else unitToMm = 1.0;               // mm (4) or unitless (0)
            }
        }
    }

    // 辅助：展开 DXF 凸度（bulge = tan(sweep/4)）圆弧段
    auto appendBulgeArc = [](QVector<QPointF>& dst, const QPointF& p1, const QPointF& p2, double bulge) {
        if (std::abs(bulge) < 1e-6) {
            dst.append(p2);
            return;
        }
        const double dx = p2.x() - p1.x();
        const double dy = p2.y() - p1.y();
        const double chord = std::hypot(dx, dy);
        if (chord < 1e-7) return;
        const double sweep = 4.0 * std::atan(bulge);
        const double halfAngle = std::abs(sweep) * 0.5;
        const double radius = chord / (2.0 * std::sin(halfAngle));
        const double sag = radius * std::cos(halfAngle);
        const double mx = 0.5 * (p1.x() + p2.x());
        const double my = 0.5 * (p1.y() + p2.y());
        const double nx = -dy / chord;
        const double ny =  dx / chord;
        const double sign = (bulge > 0.0 ? 1.0 : -1.0) * (std::abs(sweep) > M_PI ? -1.0 : 1.0);
        const double cx = mx + nx * sag * sign;
        const double cy = my + ny * sag * sign;
        const double a1 = std::atan2(p1.y() - cy, p1.x() - cx);
        const int segs = qBound(4, int(std::ceil(std::abs(sweep) / (M_PI / 18.0))), 64);
        for (int s = 1; s <= segs; ++s) {
            const double a = a1 + sweep * (double(s) / double(segs));
            dst.append(QPointF(cx + radius * std::cos(a), cy + radius * std::sin(a)));
        }
    };

    QVector<QVector<QPointF>> closedLoops;
    QVector<QPair<QPointF, QPointF>> looseSegments;

    // 2. 遍历 ENTITIES 段
    inEntities = false;
    for (int i = 0; i < pairs.size(); ) {
        const int c = pairs[i].first;
        const QString& v = pairs[i].second;
        if (c == 0 && v == QLatin1String("SECTION") && i + 1 < pairs.size() && pairs[i + 1].first == 2) {
            inEntities = (pairs[i + 1].second == QLatin1String("ENTITIES"));
            i += 2;
            continue;
        }
        if (c == 0 && v == QLatin1String("ENDSEC")) {
            inEntities = false;
            ++i;
            continue;
        }
        if (!inEntities || c != 0) {
            ++i;
            continue;
        }

        const QString entType = v;
        ++i;
        int endIdx = i;
        while (endIdx < pairs.size() && pairs[endIdx].first != 0) ++endIdx;

        if (entType == QLatin1String("LINE")) {
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
            bool hx1 = false, hy1 = false, hx2 = false, hy2 = false;
            for (int k = i; k < endIdx; ++k) {
                const int gc = pairs[k].first;
                const double dv = pairs[k].second.toDouble();
                if (gc == 10) { x1 = dv; hx1 = true; }
                else if (gc == 20) { y1 = dv; hy1 = true; }
                else if (gc == 11) { x2 = dv; hx2 = true; }
                else if (gc == 21) { y2 = dv; hy2 = true; }
            }
            if (hx1 && hy1 && hx2 && hy2) {
                QPointF a(x1 * unitToMm, y1 * unitToMm);
                QPointF b(x2 * unitToMm, y2 * unitToMm);
                if (std::hypot(b.x() - a.x(), b.y() - a.y()) > 1e-5) {
                    looseSegments.append({a, b});
                }
            }
        } else if (entType == QLatin1String("CIRCLE")) {
            double cx = 0, cy = 0, r = 0;
            for (int k = i; k < endIdx; ++k) {
                const int gc = pairs[k].first;
                const double dv = pairs[k].second.toDouble();
                if (gc == 10) cx = dv;
                else if (gc == 20) cy = dv;
                else if (gc == 40) r = dv;
            }
            if (r > 1e-5) {
                QVector<QPointF> loop;
                const int N = 96;
                loop.reserve(N);
                for (int s = 0; s < N; ++s) {
                    const double a = 2.0 * M_PI * double(s) / double(N);
                    loop.append(QPointF((cx + r * std::cos(a)) * unitToMm, (cy + r * std::sin(a)) * unitToMm));
                }
                closedLoops.append(loop);
            }
        } else if (entType == QLatin1String("ARC")) {
            double cx = 0, cy = 0, r = 0, a0 = 0, a1 = 0;
            for (int k = i; k < endIdx; ++k) {
                const int gc = pairs[k].first;
                const double dv = pairs[k].second.toDouble();
                if (gc == 10) cx = dv;
                else if (gc == 20) cy = dv;
                else if (gc == 40) r = dv;
                else if (gc == 50) a0 = dv;
                else if (gc == 51) a1 = dv;
            }
            if (r > 1e-5) {
                double sweepDeg = a1 - a0;
                while (sweepDeg <= 0.0) sweepDeg += 360.0;
                const int segs = qBound(4, int(std::ceil(sweepDeg / 10.0)), 64);
                QPointF prev((cx + r * std::cos(qDegreesToRadians(a0))) * unitToMm,
                             (cy + r * std::sin(qDegreesToRadians(a0))) * unitToMm);
                for (int s = 1; s <= segs; ++s) {
                    const double deg = a0 + sweepDeg * (double(s) / double(segs));
                    QPointF cur((cx + r * std::cos(qDegreesToRadians(deg))) * unitToMm,
                                (cy + r * std::sin(qDegreesToRadians(deg))) * unitToMm);
                    looseSegments.append({prev, cur});
                    prev = cur;
                }
            }
        } else if (entType == QLatin1String("LWPOLYLINE")) {
            struct Vtx { double x = 0, y = 0, bulge = 0; bool hasX = false, hasY = false; };
            QVector<Vtx> verts;
            int flags = 0;
            for (int k = i; k < endIdx; ++k) {
                const int gc = pairs[k].first;
                if (gc == 70) {
                    flags = pairs[k].second.toInt();
                } else if (gc == 10) {
                    verts.append(Vtx{pairs[k].second.toDouble() * unitToMm, 0.0, 0.0, true, false});
                } else if (gc == 20 && !verts.isEmpty()) {
                    verts.last().y = pairs[k].second.toDouble() * unitToMm;
                    verts.last().hasY = true;
                } else if (gc == 42 && !verts.isEmpty()) {
                    verts.last().bulge = pairs[k].second.toDouble();
                }
            }
            if (verts.size() >= 2) {
                const bool closed = ((flags & 1) != 0)
                    || (std::hypot(verts.first().x - verts.last().x, verts.first().y - verts.last().y) < 1e-2);
                QVector<QPointF> pts;
                pts.append(QPointF(verts[0].x, verts[0].y));
                for (int k = 0; k + 1 < verts.size(); ++k) {
                    appendBulgeArc(pts, QPointF(verts[k].x, verts[k].y), QPointF(verts[k + 1].x, verts[k + 1].y), verts[k].bulge);
                }
                if (closed) {
                    if (std::hypot(verts.last().x - verts.first().x, verts.last().y - verts.first().y) > 1e-4) {
                        appendBulgeArc(pts, QPointF(verts.last().x, verts.last().y), QPointF(verts.first().x, verts.first().y), verts.last().bulge);
                    }
                    if (pts.size() >= 3) closedLoops.append(pts);
                } else {
                    for (int k = 0; k + 1 < pts.size(); ++k) looseSegments.append({pts[k], pts[k + 1]});
                }
            }
        } else if (entType == QLatin1String("POLYLINE")) {
            int flags = 0;
            for (int k = i; k < endIdx; ++k) {
                if (pairs[k].first == 70) flags = pairs[k].second.toInt();
            }
            struct Vtx { double x = 0, y = 0, bulge = 0; };
            QVector<Vtx> verts;
            int cursor = endIdx;
            while (cursor < pairs.size()) {
                if (pairs[cursor].first == 0 && pairs[cursor].second == QLatin1String("VERTEX")) {
                    ++cursor;
                    Vtx vt;
                    while (cursor < pairs.size() && pairs[cursor].first != 0) {
                        if (pairs[cursor].first == 10) vt.x = pairs[cursor].second.toDouble() * unitToMm;
                        else if (pairs[cursor].first == 20) vt.y = pairs[cursor].second.toDouble() * unitToMm;
                        else if (pairs[cursor].first == 42) vt.bulge = pairs[cursor].second.toDouble();
                        ++cursor;
                    }
                    verts.append(vt);
                } else if (pairs[cursor].first == 0 && pairs[cursor].second == QLatin1String("SEQEND")) {
                    ++cursor;
                    while (cursor < pairs.size() && pairs[cursor].first != 0) ++cursor;
                    break;
                } else {
                    break;
                }
            }
            endIdx = cursor;
            if (verts.size() >= 2) {
                const bool closed = ((flags & 1) != 0)
                    || (std::hypot(verts.first().x - verts.last().x, verts.first().y - verts.last().y) < 1e-2);
                QVector<QPointF> pts;
                pts.append(QPointF(verts[0].x, verts[0].y));
                for (int k = 0; k + 1 < verts.size(); ++k) {
                    appendBulgeArc(pts, QPointF(verts[k].x, verts[k].y), QPointF(verts[k + 1].x, verts[k + 1].y), verts[k].bulge);
                }
                if (closed) {
                    if (std::hypot(verts.last().x - verts.first().x, verts.last().y - verts.first().y) > 1e-4) {
                        appendBulgeArc(pts, QPointF(verts.last().x, verts.last().y), QPointF(verts.first().x, verts.first().y), verts.last().bulge);
                    }
                    if (pts.size() >= 3) closedLoops.append(pts);
                } else {
                    for (int k = 0; k + 1 < pts.size(); ++k) looseSegments.append({pts[k], pts[k + 1]});
                }
            }
        } else if (entType == QLatin1String("SPLINE")) {
            QVector<QPointF> fitPts, ctrlPts;
            double fx = 0, cx = 0;
            bool hasFx = false, hasCx = false;
            for (int k = i; k < endIdx; ++k) {
                const int gc = pairs[k].first;
                const double dv = pairs[k].second.toDouble() * unitToMm;
                if (gc == 11) { fx = dv; hasFx = true; }
                else if (gc == 21 && hasFx) { fitPts.append(QPointF(fx, dv)); hasFx = false; }
                else if (gc == 10) { cx = dv; hasCx = true; }
                else if (gc == 20 && hasCx) { ctrlPts.append(QPointF(cx, dv)); hasCx = false; }
            }
            const QVector<QPointF>& usePts = (fitPts.size() >= 3) ? fitPts : ctrlPts;
            if (usePts.size() >= 3) {
                if (std::hypot(usePts.first().x() - usePts.last().x(), usePts.first().y() - usePts.last().y()) < 0.25) {
                    closedLoops.append(usePts);
                } else {
                    for (int k = 0; k + 1 < usePts.size(); ++k) looseSegments.append({usePts[k], usePts[k + 1]});
                }
            }
        }
        i = endIdx;
    }

    // 3. 将松散 LINE / ARC 线段首尾拼接成闭合多边形环
    if (!looseSegments.isEmpty()) {
        QVector<bool> used(looseSegments.size(), false);
        const double tol = 0.15; // 0.15 mm 端点吸附容差
        auto nearPt = [tol](const QPointF& a, const QPointF& b) {
            return std::hypot(a.x() - b.x(), a.y() - b.y()) <= tol;
        };

        // F14：原实现每次扩展都线性扫描全部未用线段，n 条独立 LINE 时为 O(n²)，
        // UI 线程上数万段即可明显卡死。改为端点网格哈希索引：
        // 端点按 tol 网格分桶，查找时只检查 3×3 邻格，均摊 O(1)。
        // 为保持与旧实现完全一致的拼接结果，候选按 (距离, 线段下标) 排序后取最优，
        // 与旧“遍历顺序 + 严格小于”的语义等价。
        struct EndpointIndex {
            double cell = 0.15;
            QHash<qint64, QVector<int>> buckets;   // key = ix * 2^32 + iy（低 32 位存 iy）
            QVector<QPair<QPointF, QPointF>> seg;
            QVector<bool>* used = nullptr;

            static qint64 keyOf(int ix, int iy) {
                // 用无符号低 32 位构造键：负坐标时避免有符号左移的未定义行为。
                return (qint64(quint32(ix)) << 32) | qint64(quint32(iy));
            }
            int cellOf(double v) const {
                // 极大坐标时 floor(v/cell) 可能超出 int 范围；先钳制再转换，避免未定义行为。
                const double c = std::floor(v / cell);
                return int(qBound(-1073741824.0, c, 1073741823.0));
            }
            void build(QVector<bool>* usedFlags) {
                used = usedFlags;
                buckets.clear();
                buckets.reserve(seg.size() * 2);
                for (int i = 0; i < seg.size(); ++i) {
                    const int ax = cellOf(seg[i].first.x()), ay = cellOf(seg[i].first.y());
                    const int bx = cellOf(seg[i].second.x()), by = cellOf(seg[i].second.y());
                    buckets[keyOf(ax, ay)].append(i);
                    if (ax != bx || ay != by) buckets[keyOf(bx, by)].append(i);
                }
            }
            // 返回最优候选；无候选时 bestIdx 为 -1。
            // 网格边长等于吸附容差，因此 3×3 邻格必然覆盖所有距离 <= tol 的端点。
            void findBest(const QPointF& tail, double tol, int& bestIdx, bool& flip) const {
                bestIdx = -1;
                flip = false;
                double bestDist = tol;
                const int cx = cellOf(tail.x()), cy = cellOf(tail.y());
                for (int dx = -1; dx <= 1; ++dx) {
                    for (int dy = -1; dy <= 1; ++dy) {
                        const auto it = buckets.constFind(keyOf(cx + dx, cy + dy));
                        if (it == buckets.constEnd()) continue;
                        for (int j : it.value()) {
                            if ((*used)[j]) continue;
                            // 同一线段可能出现在两个格子里，跳过重复命中不影响结果（结果取最小值）。
                            const double d1 = std::hypot(tail.x() - seg[j].first.x(), tail.y() - seg[j].first.y());
                            const double d2 = std::hypot(tail.x() - seg[j].second.x(), tail.y() - seg[j].second.y());
                            // 与旧线性扫描保持同一 tie-break：等距时取下标更小的线段。
                            if (d1 < bestDist || (d1 == bestDist && (bestIdx < 0 || j < bestIdx))) {
                                bestDist = d1; bestIdx = j; flip = false;
                            }
                            if (d2 < bestDist || (d2 == bestDist && (bestIdx < 0 || j < bestIdx))) {
                                bestDist = d2; bestIdx = j; flip = true;
                            }
                        }
                    }
                }
            }
        } endpointIndex;
        endpointIndex.cell = tol;
        endpointIndex.seg = looseSegments;
        endpointIndex.build(&used);

        for (int start = 0; start < looseSegments.size(); ++start) {
            if (used[start]) continue;
            used[start] = true;
            QVector<QPointF> chain;
            chain.append(looseSegments[start].first);
            chain.append(looseSegments[start].second);
            bool extended = true;
            while (extended) {
                extended = false;
                const QPointF tail = chain.last();
                if (chain.size() >= 3 && nearPt(tail, chain.first())) break;
                int bestIdx = -1;
                bool flip = false;
                endpointIndex.findBest(tail, tol, bestIdx, flip);
                if (bestIdx >= 0) {
                    used[bestIdx] = true;
                    chain.append(flip ? looseSegments[bestIdx].first : looseSegments[bestIdx].second);
                    extended = true;
                }
            }
            if (chain.size() >= 3 && nearPt(chain.first(), chain.last())) {
                chain.removeLast();
                if (chain.size() >= 3) closedLoops.append(chain);
            } else if (chain.size() >= 3) {
                // 即使未完全闭合，若围出足够面积也作为候选兜底
                closedLoops.append(chain);
            }
        }
    }

    if (closedLoops.isEmpty()) {
        res.error = QStringLiteral("未在 DXF 文件中识别到有效闭合轮廓（支持 LWPOLYLINE / POLYLINE / LINE / ARC / CIRCLE / SPLINE）。");
        return res;
    }

    // 4. 选出包围盒面积最大的外轮廓（跳过内孔）
    auto loopBBoxArea = [](const QVector<QPointF>& pts, QRectF& outRect) -> double {
        double minX = pts[0].x(), maxX = pts[0].x();
        double minY = pts[0].y(), maxY = pts[0].y();
        for (const QPointF& p : pts) {
            minX = qMin(minX, p.x()); maxX = qMax(maxX, p.x());
            minY = qMin(minY, p.y()); maxY = qMax(maxY, p.y());
        }
        outRect = QRectF(minX, minY, maxX - minX, maxY - minY);
        return outRect.width() * outRect.height();
    };

    int bestLoop = -1;
    double bestArea = 0.0;
    QRectF bestRect;
    for (int i = 0; i < closedLoops.size(); ++i) {
        QRectF r;
        const double area = loopBBoxArea(closedLoops[i], r);
        if (area > bestArea && r.width() > 1e-3 && r.height() > 1e-3) {
            bestArea = area;
            bestLoop = i;
            bestRect = r;
        }
    }
    if (bestLoop < 0) {
        res.error = QStringLiteral("DXF 轮廓尺寸过小或无效。");
        return res;
    }

    // 5. 归一化到 [0..1]×[0..1]（DXF Y 向上 -> 图像 Y 向下），去重连续近点
    QVector<QPointF> norm;
    const QVector<QPointF>& raw = closedLoops[bestLoop];
    norm.reserve(raw.size());
    for (const QPointF& p : raw) {
        const double nx = qBound(0.0, (p.x() - bestRect.left()) / bestRect.width(), 1.0);
        const double ny = qBound(0.0, 1.0 - (p.y() - bestRect.top()) / bestRect.height(), 1.0);
        const QPointF np(nx, ny);
        if (norm.isEmpty() || std::hypot(np.x() - norm.last().x(), np.y() - norm.last().y()) > 1e-5) {
            norm.append(np);
        }
    }
    if (norm.size() > 1 && std::hypot(norm.first().x() - norm.last().x(), norm.first().y() - norm.last().y()) < 1e-5) {
        norm.removeLast();
    }
    if (norm.size() < 3) {
        res.error = QStringLiteral("DXF 轮廓有效顶点数不足 3 个。");
        return res;
    }

    res.ok = true;
    res.widthMm = bestRect.width();
    res.heightMm = bestRect.height();
    res.outlineNorm = norm;
    return res;
}

bool hasUsableAlphaTransparency(const QImage& image, int alphaThreshold)
{
    if (image.isNull() || !image.hasAlphaChannel()) return false;
    const QImage rgba = (image.format() == QImage::Format_ARGB32 || image.format() == QImage::Format_ARGB32_Premultiplied)
        ? image
        : image.convertToFormat(QImage::Format_ARGB32);
    const int w = rgba.width();
    const int h = rgba.height();
    if (w < 4 || h < 4) return false;

    const int step = qMax(1, qMax(w, h) / 256);
    qint64 total = 0;
    qint64 transparent = 0;
    qint64 opaque = 0;
    const int thr = qBound(1, alphaThreshold, 254);

    for (int y = 0; y < h; y += step) {
        const QRgb* row = reinterpret_cast<const QRgb*>(rgba.constScanLine(y));
        for (int x = 0; x < w; x += step) {
            const int a = qAlpha(row[x]);
            ++total;
            if (a < thr) ++transparent;
            else ++opaque;
        }
    }
    if (total <= 0) return false;
    return (double(transparent) / double(total) >= 0.005)
        && (double(opaque) / double(total) >= 0.005);
}

namespace {

// 1D 精确平方欧氏距离变换（Felzenszwalb & Huttenlocher, O(n)）
void edt1D(const float* f, float* d, int n, std::vector<int>& v, std::vector<float>& z)
{
    int k = 0;
    v[0] = 0;
    z[0] = -1e20f;
    z[1] =  1e20f;
    for (int q = 1; q < n; ++q) {
        float s = 0.0f;
        while (true) {
            const int r = v[k];
            s = ((f[q] + float(q * q)) - (f[r] + float(r * r))) / float(2 * q - 2 * r);
            if (s <= z[k]) {
                --k;
            } else {
                break;
            }
        }
        ++k;
        v[k] = q;
        z[k] = s;
        z[k + 1] = 1e20f;
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < float(q)) ++k;
        const int r = v[k];
        const float dx = float(q - r);
        d[q] = dx * dx + f[r];
    }
}

void computeBinaryEdtSq(const std::vector<uint8_t>& mask, int w, int h, std::vector<float>& outDistSq)
{
    constexpr float kInf = 1e12f;
    outDistSq.assign(size_t(w) * size_t(h), kInf);
    const int maxDim = qMax(w, h);
    std::vector<float> f(size_t(maxDim), kInf);
    std::vector<float> d(size_t(maxDim), kInf);
    std::vector<int> v(size_t(maxDim), 0);
    std::vector<float> z(size_t(maxDim) + 1, 0.0f);

    // Column pass
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) {
            f[size_t(y)] = mask[size_t(y) * size_t(w) + size_t(x)] ? 0.0f : kInf;
        }
        edt1D(f.data(), d.data(), h, v, z);
        for (int y = 0; y < h; ++y) {
            outDistSq[size_t(y) * size_t(w) + size_t(x)] = d[size_t(y)];
        }
    }
    // Row pass
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            f[size_t(x)] = outDistSq[size_t(y) * size_t(w) + size_t(x)];
        }
        edt1D(f.data(), d.data(), w, v, z);
        for (int x = 0; x < w; ++x) {
            outDistSq[size_t(y) * size_t(w) + size_t(x)] = d[size_t(x)];
        }
    }
}

// 对单连通实心掩码（外围已保证为 0、内部孔已填实）执行 Marching Squares 提取最大闭合外轮廓
QVector<QPointF> traceOuterMarchingSquares(const std::vector<uint8_t>& solid, int w, int h)
{
    struct Seg { int x0, y0, x1, y1; }; // 坐标乘以 2 的整数半格坐标，便于无误差首尾哈希拼接
    QVector<Seg> segs;
    segs.reserve(size_t(w + h) * 4);

    auto addSeg = [&](int ax, int ay, int bx, int by) {
        if (ax == bx && ay == by) return;
        segs.append({ax, ay, bx, by});
    };

    // 2x 坐标下，格点 (x,y) 位于 (2*x, 2*y)，四边中点：
    // Top    (T): (2x+1, 2y)
    // Right  (R): (2x+2, 2y+1)
    // Bottom (B): (2x+1, 2y+2)
    // Left   (L): (2x,   2y+1)
    for (int y = 0; y < h - 1; ++y) {
        for (int x = 0; x < w - 1; ++x) {
            const int tl = solid[size_t(y) * size_t(w) + size_t(x)] ? 1 : 0;
            const int tr = solid[size_t(y) * size_t(w) + size_t(x + 1)] ? 1 : 0;
            const int br = solid[size_t(y + 1) * size_t(w) + size_t(x + 1)] ? 1 : 0;
            const int bl = solid[size_t(y + 1) * size_t(w) + size_t(x)] ? 1 : 0;
            const int idx = (tl << 3) | (tr << 2) | (br << 1) | bl;
            if (idx == 0 || idx == 15) continue;

            const int tx = 2 * x + 1, ty = 2 * y;
            const int rx = 2 * x + 2, ry = 2 * y + 1;
            const int bx = 2 * x + 1, by = 2 * y + 2;
            const int lx = 2 * x,     ly = 2 * y + 1;

            // 保持“内部 solid==1 在左侧”的统一绕序
            switch (idx) {
            case 1:  addSeg(lx, ly, bx, by); break;
            case 2:  addSeg(bx, by, rx, ry); break;
            case 3:  addSeg(lx, ly, rx, ry); break;
            case 4:  addSeg(rx, ry, tx, ty); break;
            case 5:  // saddle: 两个对角 (tl, br) 均实心 -> 连通成一体
                     addSeg(lx, ly, tx, ty);
                     addSeg(rx, ry, bx, by);
                     break;
            case 6:  addSeg(bx, by, tx, ty); break;
            case 7:  addSeg(lx, ly, tx, ty); break;
            case 8:  addSeg(tx, ty, lx, ly); break;
            case 9:  addSeg(tx, ty, bx, by); break;
            case 10: // saddle: (tr, bl) 均实心
                     addSeg(tx, ty, rx, ry);
                     addSeg(bx, by, lx, ly);
                     break;
            case 11: addSeg(tx, ty, rx, ry); break;
            case 12: addSeg(rx, ry, lx, ly); break;
            case 13: addSeg(rx, ry, bx, by); break;
            case 14: addSeg(bx, by, lx, ly); break;
            default: break;
            }
        }
    }

    if (segs.isEmpty()) return {};

    auto keyOf = [](int x2, int y2) -> quint64 {
        return (quint64(quint32(x2)) << 32) | quint64(quint32(y2));
    };

    QHash<quint64, QVector<int>> adj;
    adj.reserve(segs.size());
    for (int i = 0; i < segs.size(); ++i) {
        adj[keyOf(segs[i].x0, segs[i].y0)].append(i);
    }

    std::vector<uint8_t> used(size_t(segs.size()), 0);
    QVector<QPointF> bestLoop;
    double bestAbsArea = 0.0;

    for (int i = 0; i < segs.size(); ++i) {
        if (used[size_t(i)]) continue;
        QVector<QPointF> loop;
        int curIdx = i;
        while (curIdx >= 0 && !used[size_t(curIdx)]) {
            used[size_t(curIdx)] = 1;
            const Seg& s = segs[curIdx];
            loop.append(QPointF(double(s.x0) * 0.5, double(s.y0) * 0.5));
            const quint64 nextKey = keyOf(s.x1, s.y1);
            int nextIdx = -1;
            const auto it = adj.constFind(nextKey);
            if (it != adj.constEnd()) {
                for (int cand : it.value()) {
                    if (!used[size_t(cand)]) { nextIdx = cand; break; }
                }
            }
            curIdx = nextIdx;
        }
        if (loop.size() >= 3) {
            double area2 = 0.0;
            const int n = loop.size();
            for (int k = 0; k < n; ++k) {
                const QPointF& a = loop[k];
                const QPointF& b = loop[(k + 1) % n];
                area2 += a.x() * b.y() - b.x() * a.y();
            }
            const double absA = std::abs(area2) * 0.5;
            if (absA > bestAbsArea) {
                bestAbsArea = absA;
                bestLoop = std::move(loop);
            }
        }
    }
    return bestLoop;
}

double pointSegmentDist(const QPointF& p, const QPointF& a, const QPointF& b)
{
    const double dx = b.x() - a.x();
    const double dy = b.y() - a.y();
    const double len2 = dx * dx + dy * dy;
    if (len2 < 1e-12) return std::hypot(p.x() - a.x(), p.y() - a.y());
    const double t = qBound(0.0, ((p.x() - a.x()) * dx + (p.y() - a.y()) * dy) / len2, 1.0);
    return std::hypot(p.x() - (a.x() + t * dx), p.y() - (a.y() + t * dy));
}

void dpSimplifyOpen(const QVector<QPointF>& pts, int start, int end, double eps, std::vector<uint8_t>& keep)
{
    if (end <= start + 1) return;
    double maxDist = -1.0;
    int split = -1;
    for (int i = start + 1; i < end; ++i) {
        const double d = pointSegmentDist(pts[i], pts[start], pts[end]);
        if (d > maxDist) { maxDist = d; split = i; }
    }
    if (maxDist > eps && split > start) {
        keep[size_t(split)] = 1;
        dpSimplifyOpen(pts, start, split, eps, keep);
        dpSimplifyOpen(pts, split, end, eps, keep);
    }
}

QVector<QPointF> simplifyClosedPolygon(const QVector<QPointF>& poly, double eps)
{
    const int n = poly.size();
    if (n <= 4 || eps <= 1e-6) return poly;
    // 找距离最远的一对近似对顶点作为切分点，确保闭合简化无接缝毛刺
    int idxA = 0;
    int idxB = n / 2;
    double maxD2 = -1.0;
    for (int i = 1; i < n; ++i) {
        const double dx = poly[i].x() - poly[0].x();
        const double dy = poly[i].y() - poly[0].y();
        const double d2 = dx * dx + dy * dy;
        if (d2 > maxD2) { maxD2 = d2; idxB = i; }
    }
    maxD2 = -1.0;
    for (int i = 0; i < n; ++i) {
        const double dx = poly[i].x() - poly[idxB].x();
        const double dy = poly[i].y() - poly[idxB].y();
        const double d2 = dx * dx + dy * dy;
        if (d2 > maxD2) { maxD2 = d2; idxA = i; }
    }
    if (idxA == idxB) idxB = (idxA + n / 2) % n;

    QVector<QPointF> chain1, chain2;
    for (int k = idxA; ; k = (k + 1) % n) {
        chain1.append(poly[k]);
        if (k == idxB) break;
    }
    for (int k = idxB; ; k = (k + 1) % n) {
        chain2.append(poly[k]);
        if (k == idxA) break;
    }

    std::vector<uint8_t> keep1(size_t(chain1.size()), 0);
    keep1.front() = keep1.back() = 1;
    dpSimplifyOpen(chain1, 0, chain1.size() - 1, eps, keep1);

    std::vector<uint8_t> keep2(size_t(chain2.size()), 0);
    keep2.front() = keep2.back() = 1;
    dpSimplifyOpen(chain2, 0, chain2.size() - 1, eps, keep2);

    QVector<QPointF> out;
    for (int i = 0; i < chain1.size() - 1; ++i) {
        if (keep1[size_t(i)]) out.append(chain1[i]);
    }
    for (int i = 0; i < chain2.size() - 1; ++i) {
        if (keep2[size_t(i)]) out.append(chain2[i]);
    }
    return (out.size() >= 3) ? out : poly;
}

QVector<QPointF> smoothClosedPolygon(const QVector<QPointF>& poly, int passes)
{
    if (poly.size() < 4 || passes <= 0) return poly;
    QVector<QPointF> cur = poly;
    QVector<QPointF> tmp(cur.size());
    // Taubin (λ/μ) 保面积双步平滑：消除像素锯齿且不缩小轮廓尺寸
    constexpr double kLambda = 0.45;
    constexpr double kMu = -0.47;
    for (int p = 0; p < passes; ++p) {
        const int n = cur.size();
        for (int i = 0; i < n; ++i) {
            const QPointF avg = 0.5 * (cur[(i + n - 1) % n] + cur[(i + 1) % n]);
            tmp[i] = cur[i] + kLambda * (avg - cur[i]);
        }
        for (int i = 0; i < n; ++i) {
            const QPointF avg = 0.5 * (tmp[(i + n - 1) % n] + tmp[(i + 1) % n]);
            cur[i] = tmp[i] + kMu * (avg - tmp[i]);
        }
    }
    return cur;
}

} // namespace

AlphaOutlineResult extractOutlineFromAlpha(
    const QImage& image,
    double expandRatio,
    int smoothLevel,
    int alphaThreshold)
{
    AlphaOutlineResult res;
    if (image.isNull() || image.width() < 4 || image.height() < 4) {
        res.error = QStringLiteral("图片无效或尺寸过小。");
        return res;
    }
    if (!hasUsableAlphaTransparency(image, alphaThreshold)) {
        res.hasTransparency = false;
        res.error = QStringLiteral("当前图片未检测到有效透明背景（请使用带透明通道的 PNG/WebP 图片）。");
        return res;
    }
    res.hasTransparency = true;

    const int origW = image.width();
    const int origH = image.height();
    const int thr = qBound(1, alphaThreshold, 254);
    const double expR = qBound(0.0, expandRatio, 0.15);
    const int smLvl = qBound(0, smoothLevel, 10);

    // 1. 缩放至高效工作网格（长边 <= 400 px），兼顾毫秒级速度与亚像素精度
    constexpr int kWorkMaxDim = 400;
    int workW = origW;
    int workH = origH;
    if (qMax(origW, origH) > kWorkMaxDim) {
        const double s = double(kWorkMaxDim) / double(qMax(origW, origH));
        workW = qMax(8, int(std::round(origW * s)));
        workH = qMax(8, int(std::round(origH * s)));
    }
    QImage workImg = image.convertToFormat(QImage::Format_ARGB32);
    if (workW != origW || workH != origH) {
        workImg = workImg.scaled(workW, workH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                         .convertToFormat(QImage::Format_ARGB32);
    }

    const double workLong = double(qMax(workW, workH));
    const double dilatePx = expR * workLong;
    const int pad = int(std::ceil(dilatePx)) + 4;
    const int gw = workW + 2 * pad;
    const int gh = workH + 2 * pad;

    std::vector<uint8_t> rawMask(size_t(gw) * size_t(gh), 0);
    for (int y = 0; y < workH; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(workImg.constScanLine(y));
        const size_t dstOff = size_t(y + pad) * size_t(gw) + size_t(pad);
        for (int x = 0; x < workW; ++x) {
            if (qAlpha(row[x]) >= thr) {
                rawMask[dstOff + size_t(x)] = 1;
            }
        }
    }

    // 2. 精确欧氏距离场圆形外扩（支持 0mm 严丝合缝贴边 或 >0mm 柔和圆润白边外扩）
    std::vector<uint8_t> mask = rawMask;
    if (dilatePx > 0.25) {
        std::vector<float> distSq;
        computeBinaryEdtSq(rawMask, gw, gh, distSq);
        const float r2 = float(dilatePx * dilatePx);
        for (size_t i = 0; i < distSq.size(); ++i) {
            mask[i] = (distSq[i] <= r2) ? 1 : 0;
        }
    }

    // 3. 8-邻域连通域标记：找出所有足够大的独立主体孤岛（过滤 <0.3% 的微小散点噪点）
    std::vector<int> labels(size_t(gw) * size_t(gh), 0);
    struct CompInfo { int label = 0; int count = 0; int minX = 0, maxX = 0, minY = 0, maxY = 0; };
    QVector<CompInfo> comps;
    QQueue<int> q;
    int nextLabel = 0;
    const int dx8[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
    const int dy8[8] = {-1, -1, -1, 0, 0, 1, 1, 1};

    for (int y = 1; y < gh - 1; ++y) {
        for (int x = 1; x < gw - 1; ++x) {
            const size_t idx = size_t(y) * size_t(gw) + size_t(x);
            if (!mask[idx] || labels[idx] != 0) continue;
            ++nextLabel;
            CompInfo ci;
            ci.label = nextLabel;
            ci.minX = ci.maxX = x;
            ci.minY = ci.maxY = y;
            labels[idx] = nextLabel;
            q.enqueue(int(idx));
            while (!q.isEmpty()) {
                const int cur = q.dequeue();
                const int cx = cur % gw;
                const int cy = cur / gw;
                ++ci.count;
                ci.minX = qMin(ci.minX, cx); ci.maxX = qMax(ci.maxX, cx);
                ci.minY = qMin(ci.minY, cy); ci.maxY = qMax(ci.maxY, cy);
                for (int d = 0; d < 8; ++d) {
                    const int nx = cx + dx8[d];
                    const int ny = cy + dy8[d];
                    if (nx <= 0 || nx >= gw - 1 || ny <= 0 || ny >= gh - 1) continue;
                    const size_t nidx = size_t(ny) * size_t(gw) + size_t(nx);
                    if (mask[nidx] && labels[nidx] == 0) {
                        labels[nidx] = nextLabel;
                        q.enqueue(int(nidx));
                    }
                }
            }
            comps.append(ci);
        }
    }

    if (comps.isEmpty()) {
        res.error = QStringLiteral("未检测到有效的不透明主体区域。");
        return res;
    }

    std::sort(comps.begin(), comps.end(), [](const CompInfo& a, const CompInfo& b) {
        return a.count > b.count;
    });

    const int minIslandArea = qMax(24, int(std::round(double(workW * workH) * 0.0025)));
    const int maxIslands = 12;

    // 4. 对每个有效孤岛单独填实内孔 + Marching Squares 轮廓追踪 + Taubin 平滑 + DP 简化
    const int smoothPasses = smLvl;
    const double dpEps = 0.25 + double(smLvl) * 0.22; // work-grid pixels

    for (const CompInfo& ci : comps) {
        if (res.islands.size() >= maxIslands) break;
        if (ci.count < minIslandArea && !res.islands.isEmpty()) continue;

        // 局部裁剪小画布，极速处理每个孤岛的外部泛洪与等值线追踪
        const int bx0 = qMax(0, ci.minX - 2);
        const int by0 = qMax(0, ci.minY - 2);
        const int bx1 = qMin(gw - 1, ci.maxX + 2);
        const int by1 = qMin(gh - 1, ci.maxY + 2);
        const int lw = bx1 - bx0 + 1;
        const int lh = by1 - by0 + 1;

        std::vector<uint8_t> compMask(size_t(lw) * size_t(lh), 0);
        for (int y = by0; y <= by1; ++y) {
            for (int x = bx0; x <= bx1; ++x) {
                if (labels[size_t(y) * size_t(gw) + size_t(x)] == ci.label) {
                    compMask[size_t(y - by0) * size_t(lw) + size_t(x - bx0)] = 1;
                }
            }
        }

        // 从外框 (0,0) 4-邻域泛洪标记纯外部区域，确保单外轮廓无内孔干扰
        std::vector<uint8_t> ext(size_t(lw) * size_t(lh), 0);
        QQueue<int> fq;
        ext[0] = 1;
        fq.enqueue(0);
        const int dx4[4] = {-1, 1, 0, 0};
        const int dy4[4] = {0, 0, -1, 1};
        while (!fq.isEmpty()) {
            const int cur = fq.dequeue();
            const int cx = cur % lw;
            const int cy = cur / lw;
            for (int d = 0; d < 4; ++d) {
                const int nx = cx + dx4[d];
                const int ny = cy + dy4[d];
                if (nx < 0 || nx >= lw || ny < 0 || ny >= lh) continue;
                const size_t nidx = size_t(ny) * size_t(lw) + size_t(nx);
                if (!ext[nidx] && !compMask[nidx]) {
                    ext[nidx] = 1;
                    fq.enqueue(int(nidx));
                }
            }
        }

        std::vector<uint8_t> solid(size_t(lw) * size_t(lh), 0);
        for (size_t k = 0; k < solid.size(); ++k) {
            solid[k] = ext[k] ? 0 : 1;
        }

        QVector<QPointF> rawLoop = traceOuterMarchingSquares(solid, lw, lh);
        if (rawLoop.size() < 3) continue;

        QVector<QPointF> smoothLoop = smoothClosedPolygon(rawLoop, smoothPasses);
        QVector<QPointF> simpLoop = simplifyClosedPolygon(smoothLoop, dpEps);
        if (simpLoop.size() < 3) simpLoop = smoothLoop;

        // 映回原图归一化坐标（像素中心对齐到 [0..workW]×[0..workH]）
        QVector<QPointF> imgNormPts;
        imgNormPts.reserve(simpLoop.size());
        double minNX = 1e9, maxNX = -1e9, minNY = 1e9, maxNY = -1e9;
        for (const QPointF& pt : simpLoop) {
            const double wx = (pt.x() + double(bx0) - double(pad) + 0.5) / double(workW);
            const double wy = (pt.y() + double(by0) - double(pad) + 0.5) / double(workH);
            imgNormPts.append(QPointF(wx, wy));
            minNX = qMin(minNX, wx); maxNX = qMax(maxNX, wx);
            minNY = qMin(minNY, wy); maxNY = qMax(maxNY, wy);
        }

        const double bwN = maxNX - minNX;
        const double bhN = maxNY - minNY;
        if (bwN <= 1e-4 || bhN <= 1e-4) continue;

        AlphaIsland isl;
        isl.id = res.islands.size();
        isl.areaPx = double(ci.count);
        isl.contentRectNorm = QRectF(minNX, minNY, bwN, bhN);
        isl.aspectRatio = (bwN * double(origW)) / qMax(1e-6, bhN * double(origH));
        isl.outlineInImageNorm = imgNormPts;
        isl.outlineNorm.reserve(imgNormPts.size());
        for (const QPointF& p : imgNormPts) {
            isl.outlineNorm.append(QPointF(
                qBound(0.0, (p.x() - minNX) / bwN, 1.0),
                qBound(0.0, (p.y() - minNY) / bhN, 1.0)));
        }
        res.islands.append(isl);
    }

    if (res.islands.isEmpty()) {
        res.error = QStringLiteral("透明轮廓提取失败，未生成有效闭合板框。");
        return res;
    }

    res.ok = true;
    res.selectedIndex = 0;
    res.contentRectNorm = res.islands[0].contentRectNorm;
    res.aspectRatio = res.islands[0].aspectRatio;
    res.outlineNorm = res.islands[0].outlineNorm;
    return res;
}

namespace {

bool parseSvgLengthToMm(const QString& raw, double& outMm, bool& outIsPhysical)
{
    outMm = 0.0;
    outIsPhysical = false;
    const QString s = raw.trimmed();
    if (s.isEmpty() || s.endsWith(QLatin1Char('%'))) return false;

    static const QRegularExpression re(
        QStringLiteral("^([+-]?(?:\\d+(?:\\.\\d*)?|\\.\\d+)(?:[eE][+-]?\\d+)?)\\s*([a-zA-Z]*)$"));
    const QRegularExpressionMatch m = re.match(s);
    if (!m.hasMatch()) return false;

    bool ok = false;
    const double val = m.captured(1).toDouble(&ok);
    if (!ok || !std::isfinite(val) || val <= 0.0) return false;

    const QString unit = m.captured(2).toLower();
    if (unit == QStringLiteral("mm")) {
        outMm = val;
        outIsPhysical = true;
        return true;
    }
    if (unit == QStringLiteral("cm")) {
        outMm = val * 10.0;
        outIsPhysical = true;
        return true;
    }
    if (unit == QStringLiteral("in")) {
        outMm = val * 25.4;
        outIsPhysical = true;
        return true;
    }
    if (unit == QStringLiteral("pt")) {
        outMm = val * (25.4 / 72.0);
        outIsPhysical = true;
        return true;
    }
    if (unit == QStringLiteral("pc")) {
        outMm = val * (25.4 / 6.0);
        outIsPhysical = true;
        return true;
    }
    if (unit.isEmpty() || unit == QStringLiteral("px")) {
        outMm = val * (25.4 / 96.0);
        outIsPhysical = false;
        return true;
    }
    return false;
}

void readSvgRootPhysicalSize(const QString& svgFilePath, double& outWidthMm, double& outHeightMm, bool& outHasPhysical)
{
    outWidthMm = 0.0;
    outHeightMm = 0.0;
    outHasPhysical = false;

    QFile f(svgFilePath);
    if (!f.open(QIODevice::ReadOnly)) return;
    QXmlStreamReader xml(&f);
    while (!xml.atEnd()) {
        if (xml.readNext() == QXmlStreamReader::StartElement
            && xml.name().compare(QStringLiteral("svg"), Qt::CaseInsensitive) == 0) {
            const auto attrs = xml.attributes();
            double wMm = 0.0, hMm = 0.0;
            bool wPhys = false, hPhys = false;
            const bool hasW = parseSvgLengthToMm(attrs.value(QStringLiteral("width")).toString(), wMm, wPhys);
            const bool hasH = parseSvgLengthToMm(attrs.value(QStringLiteral("height")).toString(), hMm, hPhys);
            if (hasW && hasH && wPhys && hPhys) {
                outWidthMm = wMm;
                outHeightMm = hMm;
                outHasPhysical = true;
            }
            break;
        }
    }
}

} // namespace

DxfOutlineResult parseSvgOutline(const QString& svgFilePath)
{
    DxfOutlineResult res;
    const QFileInfo fi(svgFilePath);
    if (!fi.exists() || !fi.isFile()) {
        res.error = QStringLiteral("无法打开 SVG 文件：%1").arg(svgFilePath);
        return res;
    }
    constexpr qint64 kMaxSvgBytes = 32LL * 1024 * 1024;
    if (fi.size() <= 0 || fi.size() > kMaxSvgBytes) {
        res.error = QStringLiteral("SVG 文件为空或超过 32 MB 限制，已拒绝解析。");
        return res;
    }

    QSvgRenderer renderer(svgFilePath);
    if (!renderer.isValid()) {
        res.error = QStringLiteral("SVG 文件格式无效或无法解析：%1").arg(fi.fileName());
        return res;
    }

    double rootWidthMm = 0.0;
    double rootHeightMm = 0.0;
    bool hasRootPhysical = false;
    readSvgRootPhysicalSize(svgFilePath, rootWidthMm, rootHeightMm, hasRootPhysical);

    QSizeF svgSize = renderer.viewBoxF().size();
    if (svgSize.width() <= 1e-4 || svgSize.height() <= 1e-4) {
        svgSize = QSizeF(renderer.defaultSize());
    }
    if (svgSize.width() <= 1e-4 || svgSize.height() <= 1e-4) {
        if (hasRootPhysical) {
            svgSize = QSizeF(rootWidthMm, rootHeightMm);
        } else {
            res.error = QStringLiteral("SVG 缺少有效的 viewBox 或宽高定义。");
            return res;
        }
    }

    // 将 SVG 渲染到高分辨率透明画布（保留四周安全留边，防止贴边图形/描边被裁断）
    const double aspect = svgSize.width() / qMax(1e-6, svgSize.height());
    constexpr int kLongEdge = 1200;
    constexpr int kMargin = 24;
    int drawW = kLongEdge;
    int drawH = kLongEdge;
    if (aspect >= 1.0) {
        drawW = kLongEdge;
        drawH = qMax(32, int(std::round(double(kLongEdge) / aspect)));
    } else {
        drawH = kLongEdge;
        drawW = qMax(32, int(std::round(double(kLongEdge) * aspect)));
    }

    const int canvasW = drawW + kMargin * 2;
    const int canvasH = drawH + kMargin * 2;
    QImage rendered(canvasW, canvasH, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    {
        QPainter p(&rendered);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        renderer.render(&p, QRectF(kMargin, kMargin, drawW, drawH));
    }

    // 统计非透明像素并做外边界泛洪填充：
    // - 实心填充 SVG：!exterior 即为精确实体轮廓
    // - 仅描边（fill="none"）的闭合 SVG 轮廓：泛洪填充会自动把闭合线框内部变成实心板体
    constexpr int kAlphaThresh = 16;
    const size_t total = size_t(canvasW) * size_t(canvasH);
    std::vector<uint8_t> ink(total, 0);
    int inkCount = 0;
    for (int y = 0; y < canvasH; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(rendered.constScanLine(y));
        const size_t base = size_t(y) * size_t(canvasW);
        for (int x = 0; x < canvasW; ++x) {
            if (qAlpha(row[x]) >= kAlphaThresh) {
                ink[base + size_t(x)] = 1;
                ++inkCount;
            }
        }
    }
    if (inkCount < 16) {
        res.error = QStringLiteral("SVG 文件中未检测到可见的闭合板框图形。");
        return res;
    }

    std::vector<uint8_t> exterior(total, 0);
    QQueue<int> q;
    auto pushBorder = [&](int x, int y) {
        const size_t idx = size_t(y) * size_t(canvasW) + size_t(x);
        if (!ink[idx] && !exterior[idx]) {
            exterior[idx] = 1;
            q.enqueue(int(idx));
        }
    };
    for (int x = 0; x < canvasW; ++x) {
        pushBorder(x, 0);
        pushBorder(x, canvasH - 1);
    }
    for (int y = 1; y < canvasH - 1; ++y) {
        pushBorder(0, y);
        pushBorder(canvasW - 1, y);
    }
    static constexpr int dx4[4] = {1, -1, 0, 0};
    static constexpr int dy4[4] = {0, 0, 1, -1};
    while (!q.isEmpty()) {
        const int cur = q.dequeue();
        const int cx = cur % canvasW;
        const int cy = cur / canvasW;
        for (int d = 0; d < 4; ++d) {
            const int nx = cx + dx4[d];
            const int ny = cy + dy4[d];
            if (nx < 0 || ny < 0 || nx >= canvasW || ny >= canvasH) continue;
            const size_t nidx = size_t(ny) * size_t(canvasW) + size_t(nx);
            if (!ink[nidx] && !exterior[nidx]) {
                exterior[nidx] = 1;
                q.enqueue(int(nidx));
            }
        }
    }

    QImage solidMask(canvasW, canvasH, QImage::Format_ARGB32);
    solidMask.fill(Qt::transparent);
    int minX = canvasW, maxX = -1, minY = canvasH, maxY = -1;
    int solidCount = 0;
    for (int y = 0; y < canvasH; ++y) {
        QRgb* dst = reinterpret_cast<QRgb*>(solidMask.scanLine(y));
        const size_t base = size_t(y) * size_t(canvasW);
        for (int x = 0; x < canvasW; ++x) {
            if (!exterior[base + size_t(x)]) {
                dst[x] = qRgba(255, 255, 255, 255);
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
                ++solidCount;
            }
        }
    }
    if (solidCount < 16 || maxX <= minX || maxY <= minY) {
        res.error = QStringLiteral("SVG 图形面积过小或未形成有效外轮廓。");
        return res;
    }

    // 复用成熟的透明轮廓提取管线（最大孤岛 + 边界追踪 + 平滑简化）
    const AlphaOutlineResult alphaRes = extractOutlineFromAlpha(solidMask, 0.0, 2, 128);
    if (!alphaRes.ok || alphaRes.outlineNorm.size() < 3) {
        res.error = alphaRes.error.isEmpty()
            ? QStringLiteral("SVG 外轮廓提取失败，请检查图形是否闭合。")
            : alphaRes.error;
        return res;
    }

    const double bboxW = double(maxX - minX + 1);
    const double bboxH = double(maxY - minY + 1);
    double outW = 0.0;
    double outH = 0.0;
    if (hasRootPhysical && rootWidthMm > 0.5 && rootHeightMm > 0.5) {
        outW = rootWidthMm * (bboxW / double(drawW));
        outH = rootHeightMm * (bboxH / double(drawH));
    }
    if (outW < 1.0 || outH < 1.0 || outW > 2000.0 || outH > 2000.0) {
        const double bbAspect = bboxW / qMax(1.0, bboxH);
        if (bbAspect >= 1.0) {
            outW = 100.0;
            outH = 100.0 / bbAspect;
        } else {
            outH = 100.0;
            outW = 100.0 * bbAspect;
        }
    }

    res.ok = true;
    res.widthMm = outW;
    res.heightMm = outH;
    res.outlineNorm = alphaRes.outlineNorm;
    return res;
}

DxfOutlineResult parseVectorOutline(const QString& filePath)
{
    const QString suffix = QFileInfo(filePath).suffix().toLower();
    if (suffix == QStringLiteral("svg")) {
        return parseSvgOutline(filePath);
    }
    return parseDxfOutline(filePath);
}

} // namespace BoardShape
