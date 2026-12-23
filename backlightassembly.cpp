#include "backlightassembly.h"

#include <QJsonArray>
#include <QtMath>
#include <algorithm>
#include <cmath>

bool BacklightAssemblyConfig::operator==(const BacklightAssemblyConfig& o) const {
    return enabled == o.enabled
        && showDriverBoardIn3D == o.showDriverBoardIn3D
        && linkRadiusToStandoff == o.linkRadiusToStandoff
        && standoffSpec == o.standoffSpec
        && std::abs(standoffHeightMm - o.standoffHeightMm) <= 1e-4
        && standoffCount == o.standoffCount
        && lightSourceMode == o.lightSourceMode
        && smdPackage == o.smdPackage
        && allowFil26mm == o.allowFil26mm
        && allowFil38mm == o.allowFil38mm
        && allowFil53mm == o.allowFil53mm
        && fixedCatalogColor == o.fixedCatalogColor
        && powerMode == o.powerMode
        && chargerIc == o.chargerIc
        && batteryConnector == o.batteryConnector
        && includeBatteryProtection == o.includeBatteryProtection
        && controlMode == o.controlMode
        && dimmerIc == o.dimmerIc
        && passivePackage == o.passivePackage
        && usbEdge == o.usbEdge
        && usbPosPct == o.usbPosPct
        && controlEdge == o.controlEdge
        && controlPosPct == o.controlPosPct
        && driverMaskColor == o.driverMaskColor
        && panelizeMode == o.panelizeMode;
}

QJsonObject BacklightAssemblyConfig::toJson() const {
    QJsonObject o;
    o["enabled"] = enabled;
    o["showDriverBoardIn3D"] = showDriverBoardIn3D;
    o["linkRadiusToStandoff"] = linkRadiusToStandoff;
    o["standoffSpec"] = standoffSpec;
    o["standoffHeightMm"] = standoffHeightMm;
    o["standoffCount"] = standoffCount;
    o["lightSourceMode"] = lightSourceMode;
    o["smdPackage"] = smdPackage;
    o["allowFil26mm"] = allowFil26mm;
    o["allowFil38mm"] = allowFil38mm;
    o["allowFil53mm"] = allowFil53mm;
    o["fixedCatalogColor"] = fixedCatalogColor;
    o["powerMode"] = powerMode;
    o["chargerIc"] = chargerIc;
    o["batteryConnector"] = batteryConnector;
    o["includeBatteryProtection"] = includeBatteryProtection;
    o["controlMode"] = controlMode;
    o["dimmerIc"] = dimmerIc;
    o["passivePackage"] = passivePackage;
    o["usbEdge"] = usbEdge;
    o["usbPosPct"] = usbPosPct;
    o["controlEdge"] = controlEdge;
    o["controlPosPct"] = controlPosPct;
    o["driverMaskColor"] = driverMaskColor;
    o["panelizeMode"] = panelizeMode;
    return o;
}

BacklightAssemblyConfig BacklightAssemblyConfig::fromJson(const QJsonObject& obj) {
    BacklightAssemblyConfig c;
    c.enabled = obj.value("enabled").toBool(false);
    c.showDriverBoardIn3D = obj.value("showDriverBoardIn3D").toBool(true);
    c.linkRadiusToStandoff = obj.value("linkRadiusToStandoff").toBool(true);
    c.standoffSpec = qBound(0, obj.value("standoffSpec").toInt(StandoffM2), 1);
    c.standoffHeightMm = qBound(2.0, obj.value("standoffHeightMm").toDouble(4.0), 10.0);
    c.standoffCount = (obj.value("standoffCount").toInt(4) == 2) ? 2 : 4;
    c.lightSourceMode = qBound(0, obj.value("lightSourceMode").toInt(SmdPoint), 2);
    c.smdPackage = qBound(0, obj.value("smdPackage").toInt(Smd0805), 2);
    c.allowFil26mm = obj.value("allowFil26mm").toBool(true);
    c.allowFil38mm = obj.value("allowFil38mm").toBool(true);
    c.allowFil53mm = obj.value("allowFil53mm").toBool(true);
    c.fixedCatalogColor = qBound(-1, obj.value("fixedCatalogColor").toInt(-1), CatalogColorCount - 1);
    c.powerMode = qBound(0, obj.value("powerMode").toInt(Usb5V), 1);
    c.chargerIc = qBound(0, obj.value("chargerIc").toInt(ChargerTP4056), 2);
    c.batteryConnector = qBound(0, obj.value("batteryConnector").toInt(ConnPH20), 2);
    c.includeBatteryProtection = obj.value("includeBatteryProtection").toBool(false);
    c.controlMode = qBound(0, obj.value("controlMode").toInt(CapacitiveTouchDimmer), 4);
    c.dimmerIc = qBound(0, obj.value("dimmerIc").toInt(IcSGL8022W), 2);
    c.passivePackage = qBound(0, obj.value("passivePackage").toInt(Pkg0805), 2);
    c.usbEdge = qBound(0, obj.value("usbEdge").toInt(EdgeBottom), 3);
    c.usbPosPct = qBound(15, obj.value("usbPosPct").toInt(50), 85);
    c.controlEdge = qBound(0, obj.value("controlEdge").toInt(EdgeRight), 3);
    c.controlPosPct = qBound(15, obj.value("controlPosPct").toInt(65), 85);
    c.driverMaskColor = qBound(0, obj.value("driverMaskColor").toInt(4), 6);
    c.panelizeMode = qBound(0, obj.value("panelizeMode").toInt(DualIndependent), 2);
    return c;
}

namespace BacklightAssembly {

namespace {

int nearestE24Resistor(double ohm) {
    if (ohm <= 1.0) return 1;
    static const int kE24[] = {
        10, 11, 12, 13, 15, 16, 18, 20, 22, 24, 27, 30,
        33, 36, 39, 43, 47, 51, 56, 62, 68, 75, 82, 91
    };
    double best = 10.0;
    double bestErr = 1e18;
    for (int dec = 0; dec <= 5; ++dec) {
        const double mult = std::pow(10.0, dec - 1);
        for (int base : kE24) {
            const double val = double(base) * mult;
            const double err = std::abs(val - ohm);
            if (err < bestErr) {
                bestErr = err;
                best = val;
            }
        }
    }
    return qMax(1, int(std::round(best)));
}

bool pointInNormPoly(const QVector<QPointF>& poly, double nx, double ny) {
    bool inside = false;
    for (int i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const double xi = poly[i].x(), yi = poly[i].y();
        const double xj = poly[j].x(), yj = poly[j].y();
        if (((yi > ny) != (yj > ny)) && (nx < (xj - xi) * (ny - yi) / (yj - yi) + xi)) {
            inside = !inside;
        }
    }
    return inside;
}

double pointToSegmentDist(double px, double py, double ax, double ay, double bx, double by) {
    const double dx = bx - ax;
    const double dy = by - ay;
    const double l2 = dx * dx + dy * dy;
    const double t = (l2 > 1e-12) ? qBound(0.0, ((px - ax) * dx + (py - ay) * dy) / l2, 1.0) : 0.0;
    return std::hypot(px - (ax + t * dx), py - (ay + t * dy));
}

bool pointSafeForStandoffPx(
    const BoardShapeConfig& boardShape,
    const BoardShape::PixelGeometry& geom,
    double x, double y,
    int w, int h,
    double edgeClearPx,
    double holeClearPx)
{
    if (x < edgeClearPx || x > double(w) - edgeClearPx || y < edgeClearPx || y > double(h) - edgeClearPx) {
        return false;
    }
    if (boardShape.hasCustomOutline()) {
        if (!pointInNormPoly(boardShape.customOutlineNorm, x / double(w), y / double(h))) {
            return false;
        }
        const int n = boardShape.customOutlineNorm.size();
        for (int i = 0; i < n; ++i) {
            const QPointF& a = boardShape.customOutlineNorm[i];
            const QPointF& b = boardShape.customOutlineNorm[(i + 1) % n];
            if (pointToSegmentDist(x, y, a.x() * w, a.y() * h, b.x() * w, b.y() * h) < edgeClearPx) {
                return false;
            }
        }
    } else {
        const double r = (qBound(0, boardShape.cornerRadiusPct, 50) / 100.0) * double(qMin(w, h));
        if (r > 0.5 && BoardShape::roundedRectSdf(x, y, double(w), double(h), r) > -edgeClearPx) {
            return false;
        }
    }
    if (geom.holeEnabled) {
        const double excl = qMax(geom.holeRadius, geom.ringOuterRadius) + holeClearPx;
        if (BoardShape::holeCenterDist(geom, x + geom.padLeft, y + geom.padTop) < excl) {
            return false;
        }
    }
    return true;
}

} // namespace

QVector<FilamentSpecInfo> allFilamentSpecs() {
    return {
        {26, 17, 3.0,  70, 1.7, QStringLiteral("26mm (发光17mm · 3V 70mA)")},
        {38, 30, 3.0,  90, 1.8, QStringLiteral("38mm (发光30mm · 3V 90mA)")},
        {53, 45, 3.0, 120, 1.9, QStringLiteral("53mm (发光45mm · 3V 120mA)")}
    };
}

FilamentSpecInfo filamentSpecForLength(int totalLengthMm) {
    const auto specs = allFilamentSpecs();
    for (const auto& s : specs) {
        if (s.totalLengthMm == totalLengthMm) return s;
    }
    return specs[1]; // default 38mm
}

SmdPackageInfo smdPackageInfo(int smdPackage) {
    switch (smdPackage) {
    case BacklightAssemblyConfig::Smd0603:
        return {0, QStringLiteral("0603"), 1.6, 0.8, 0.65, 15};
    case BacklightAssemblyConfig::Smd2835:
        return {2, QStringLiteral("2835"), 3.5, 2.8, 0.85, 60};
    case BacklightAssemblyConfig::Smd0805:
    default:
        return {1, QStringLiteral("0805"), 2.0, 1.25, 0.80, 20};
    }
}

QVector<CatalogColorInfo> allCatalogColors() {
    return {
        {BacklightAssemblyConfig::WarmWhite2700K, QStringLiteral("暖光 2700K"), QStringLiteral("Warm 2700K"), QColor(255, 208, 138), 2.85, 2.90},
        {BacklightAssemblyConfig::CoolWhite6500K, QStringLiteral("白光 6500K"), QStringLiteral("White 6500K"), QColor(242, 249, 255), 2.95, 2.95},
        {BacklightAssemblyConfig::Red,            QStringLiteral("红光"),       QStringLiteral("Red"),         QColor(255,  64,  54), 2.00, 2.75},
        {BacklightAssemblyConfig::Blue,           QStringLiteral("蓝光"),       QStringLiteral("Blue"),        QColor( 56, 146, 255), 2.95, 2.95},
        {BacklightAssemblyConfig::Pink,           QStringLiteral("粉光"),       QStringLiteral("Pink"),        QColor(255, 102, 196), 2.95, 2.95},
        {BacklightAssemblyConfig::Green,          QStringLiteral("绿光"),       QStringLiteral("Green"),       QColor( 64, 232, 112), 2.95, 2.95}
    };
}

CatalogColorInfo catalogColorInfo(int colorId) {
    const auto colors = allCatalogColors();
    if (colorId >= 0 && colorId < colors.size()) return colors[colorId];
    return colors[BacklightAssemblyConfig::WarmWhite2700K];
}

int matchCatalogColor(const QColor& sampleRgb) {
    int h = 0, s = 0, v = 0;
    sampleRgb.getHsv(&h, &s, &v);
    if (s < 38 || h < 0) {
        // 低饱和度：偏暖归暖白 2700K，偏冷/纯白归白光 6500K
        if (sampleRgb.blue() > sampleRgb.red() + 6) {
            return BacklightAssemblyConfig::CoolWhite6500K;
        }
        return (sampleRgb.red() > sampleRgb.blue() + 10)
            ? BacklightAssemblyConfig::WarmWhite2700K
            : BacklightAssemblyConfig::CoolWhite6500K;
    }
    // 彩色按色相分区映射到 6 种市售现货色
    if (h >= 340 || h < 22) return BacklightAssemblyConfig::Red;
    if (h >= 22 && h < 66)  return BacklightAssemblyConfig::WarmWhite2700K;
    if (h >= 66 && h < 165) return BacklightAssemblyConfig::Green;
    if (h >= 165 && h < 268) return BacklightAssemblyConfig::Blue;
    return BacklightAssemblyConfig::Pink; // 268..339
}

double standoffHoleDiameterMm(int standoffSpec) {
    return (standoffSpec == BacklightAssemblyConfig::StandoffM1_6) ? 1.8 : 2.2;
}

double standoffOuterDiameterMm(int standoffSpec) {
    return (standoffSpec == BacklightAssemblyConfig::StandoffM1_6) ? 3.6 : 4.6;
}

double passiveRatedPowerMw(int passivePackage) {
    switch (passivePackage) {
    case BacklightAssemblyConfig::Pkg0603: return 100.0;
    case BacklightAssemblyConfig::Pkg1206: return 250.0;
    case BacklightAssemblyConfig::Pkg0805:
    default: return 125.0;
    }
}

QString passivePackageName(int passivePackage) {
    switch (passivePackage) {
    case BacklightAssemblyConfig::Pkg0603: return QStringLiteral("0603");
    case BacklightAssemblyConfig::Pkg1206: return QStringLiteral("1206");
    case BacklightAssemblyConfig::Pkg0805:
    default: return QStringLiteral("0805");
    }
}

QString chargerIcName(int chargerIc) {
    switch (chargerIc) {
    case BacklightAssemblyConfig::ChargerTP4057:   return QStringLiteral("TP4057 (SOT23-6)");
    case BacklightAssemblyConfig::ChargerLGS4056H: return QStringLiteral("LGS4056H (SOP-8)");
    case BacklightAssemblyConfig::ChargerTP4056:
    default: return QStringLiteral("TP4056 (SOP-8)");
    }
}

QString dimmerIcName(int dimmerIc) {
    switch (dimmerIc) {
    case BacklightAssemblyConfig::IcTTP223:   return QStringLiteral("TTP223 (SOT23-6)");
    case BacklightAssemblyConfig::IcEC190708: return QStringLiteral("EC190708 (SOT23-6)");
    case BacklightAssemblyConfig::IcSGL8022W:
    default: return QStringLiteral("SGL8022W (SOP-8)");
    }
}

QString batteryConnectorName(int conn) {
    switch (conn) {
    case BacklightAssemblyConfig::ConnMX125:      return QStringLiteral("MX1.25 2P");
    case BacklightAssemblyConfig::ConnSolderPads: return QStringLiteral("超薄焊盘");
    case BacklightAssemblyConfig::ConnPH20:
    default: return QStringLiteral("PH2.0 2P");
    }
}

QSizeF resolveBoardPhysicalMm(const BoardShapeConfig& boardShape, const QSize& artSize) {
    if (boardShape.physicalWidthMm > 1.0 && boardShape.physicalHeightMm > 1.0) {
        return QSizeF(boardShape.physicalWidthMm, boardShape.physicalHeightMm);
    }
    const double w = artSize.isValid() && artSize.width() > 0 ? double(artSize.width()) : 1000.0;
    const double h = artSize.isValid() && artSize.height() > 0 ? double(artSize.height()) : 1000.0;
    const double aspect = w / qMax(1.0, h);
    if (aspect >= 1.0) return QSizeF(100.0, 100.0 / aspect);
    return QSizeF(100.0 * aspect, 100.0);
}

QVector<QPointF> computeStandoffPositionsNorm(
    const BacklightAssemblyConfig& cfg,
    const BoardShapeConfig& boardShape,
    const QSize& artSize)
{
    QVector<QPointF> out;
    if (!cfg.enabled || !artSize.isValid() || artSize.isEmpty()) return out;

    const int w = artSize.width();
    const int h = artSize.height();
    const QSizeF physMm = resolveBoardPhysicalMm(boardShape, artSize);
    const double pxPerMm = 0.5 * (double(w) / physMm.width() + double(h) / physMm.height());
    const double outerRadMm = 0.5 * standoffOuterDiameterMm(cfg.standoffSpec);
    const double edgeClearPx = qMax(6.0, (outerRadMm + 1.6) * pxPerMm);
    const double holeClearPx = qMax(6.0, (outerRadMm + 2.0) * pxPerMm);

    const BoardShape::PixelGeometry geom = BoardShape::resolvePixelGeometry(boardShape, artSize, false);

    QVector<QPointF> targets;
    if (cfg.standoffCount == 2) {
        if (w >= h) {
            targets = {QPointF(0.10, 0.50), QPointF(0.90, 0.50)};
        } else {
            targets = {QPointF(0.50, 0.10), QPointF(0.50, 0.90)};
        }
    } else {
        targets = {
            QPointF(0.08, 0.08),
            QPointF(0.92, 0.08),
            QPointF(0.08, 0.92),
            QPointF(0.92, 0.92)
        };
    }

    const double cx = 0.5 * double(w);
    const double cy = 0.5 * double(h);
    const double minPeerDistPx = qMax(12.0, (standoffOuterDiameterMm(cfg.standoffSpec) + 4.0) * pxPerMm);

    for (const QPointF& tn : targets) {
        const double tx = tn.x() * double(w);
        const double ty = tn.y() * double(h);
        QPointF chosen(-1.0, -1.0);
        // 沿目标角向板心方向搜索第一个满足安全边距的定位点（自动贴合圆角与异形轮廓）
        for (int step = 0; step <= 40; ++step) {
            const double alpha = double(step) / 40.0;
            const double px = tx + (cx - tx) * alpha;
            const double py = ty + (cy - ty) * alpha;
            if (!pointSafeForStandoffPx(boardShape, geom, px, py, w, h, edgeClearPx, holeClearPx)) {
                continue;
            }
            bool clash = false;
            for (const QPointF& prev : out) {
                if (std::hypot(px - prev.x() * w, py - prev.y() * h) < minPeerDistPx) {
                    clash = true;
                    break;
                }
            }
            if (!clash) {
                chosen = QPointF(px / double(w), py / double(h));
                break;
            }
        }
        if (chosen.x() >= 0.0) {
            out.append(chosen);
        }
    }
    return out;
}

int computePhysicalLightRadiusPx(
    const BacklightAssemblyConfig& cfg,
    const BoardShapeConfig& boardShape,
    const QSize& artSize)
{
    const QSizeF physMm = resolveBoardPhysicalMm(boardShape, artSize);
    const double w = artSize.isValid() && artSize.width() > 0 ? double(artSize.width()) : 800.0;
    const double h = artSize.isValid() && artSize.height() > 0 ? double(artSize.height()) : 800.0;
    const double pxPerMm = 0.5 * (w / physMm.width() + h / physMm.height());

    // 光学传播半角估算：贴片 LED（120° 半角≈60°，tan60°≈1.73）与 360° 灯丝（散射更宽）
    // 叠加 FR-4 1.6mm 玻璃纤维漫射底距（约 2.8mm 等效扩散）
    const double hMm = qBound(2.0, cfg.standoffHeightMm, 10.0);
    double spreadMm = (cfg.lightSourceMode == BacklightAssemblyConfig::DiscreteFilament)
        ? (hMm * 2.35 + 8.5)
        : (hMm * 1.85 + 5.0);
    if (cfg.lightSourceMode == BacklightAssemblyConfig::SmdPoint
        && cfg.smdPackage == BacklightAssemblyConfig::Smd2835) {
        spreadMm += 2.2;
    }
    return qBound(20, int(std::round(spreadMm * pxPerMm)), 600);
}

QJsonObject ElectricalSummary::toJson() const {
    QJsonObject o;
    o["ledCount"] = ledCount;
    o["totalCurrentMa"] = totalCurrentMa;
    o["supplyVoltageV"] = supplyVoltageV;
    o["totalPowerMw"] = std::round(totalPowerMw * 10.0) / 10.0;
    o["maxResistorPowerMw"] = maxResistorPowerMw;
    o["recommendedResistorOhm"] = recommendedResistorOhm;
    o["fil26Count"] = fil26Count;
    o["fil38Count"] = fil38Count;
    o["fil53Count"] = fil53Count;
    QJsonObject byColor;
    const auto colors = allCatalogColors();
    for (int i = 0; i < colors.size() && i < colorCounts.size(); ++i) {
        if (colorCounts[i] > 0) {
            byColor.insert(colors[i].nameZh, colorCounts[i]);
        }
    }
    o["colorCounts"] = byColor;
    QJsonArray warnArr;
    for (const QString& w : warnings) warnArr.append(w);
    o["warnings"] = warnArr;
    o["summaryZh"] = summaryTextZh;
    o["summaryEn"] = summaryTextEn;
    return o;
}

ElectricalSummary computeElectricalSummary(
    const BacklightAssemblyConfig& cfg,
    const BoardShapeConfig& boardShape,
    const QSize& artSize,
    const QVector<LEDStrip>& leds)
{
    ElectricalSummary s;
    s.colorCounts.fill(0, BacklightAssemblyConfig::CatalogColorCount);
    s.ledCount = leds.size();
    // USB 5.0V；锂电满电 4.2V 作为最严苛限流电阻功率计算基准
    s.supplyVoltageV = (cfg.powerMode == BacklightAssemblyConfig::Usb5V) ? 5.0 : 4.2;

    const auto smdInfo = smdPackageInfo(cfg.smdPackage);
    double maxResMw = 0.0;
    double repResOhm = 0.0;

    for (const LEDStrip& led : leds) {
        const int cid = (led.catalogColorId >= 0 && led.catalogColorId < BacklightAssemblyConfig::CatalogColorCount)
            ? led.catalogColorId
            : matchCatalogColor(led.color);
        s.colorCounts[cid] += 1;
        const CatalogColorInfo cinfo = catalogColorInfo(cid);

        int curMa = 0;
        double vf = 2.95;
        if (led.isPoint) {
            const auto pi = smdPackageInfo(led.smdPackage);
            curMa = pi.nominalCurrentMa;
            vf = cinfo.smdVf;
        } else if (led.filamentLengthMm > 0) {
            const auto fi = filamentSpecForLength(led.filamentLengthMm);
            curMa = fi.nominalCurrentMa;
            vf = cinfo.filamentVf;
            if (led.filamentLengthMm == 26) ++s.fil26Count;
            else if (led.filamentLengthMm == 53) ++s.fil53Count;
            else ++s.fil38Count;
        } else {
            curMa = smdInfo.nominalCurrentMa;
            vf = cinfo.smdVf;
        }

        s.totalCurrentMa += curMa;
        const double vDrop = qMax(0.25, s.supplyVoltageV - vf);
        const double iAmp = double(curMa) / 1000.0;
        const double rOhm = vDrop / qMax(1e-4, iAmp);
        const double rPowMw = vDrop * double(curMa);
        if (rPowMw > maxResMw) {
            maxResMw = rPowMw;
            repResOhm = rOhm;
        }
    }

    s.totalPowerMw = s.supplyVoltageV * double(s.totalCurrentMa);
    s.maxResistorPowerMw = int(std::ceil(maxResMw));
    s.recommendedResistorOhm = (repResOhm > 0.0) ? nearestE24Resistor(repResOhm) : 0;

    // 自动工程预警
    const double ratedMw = passiveRatedPowerMw(cfg.passivePackage);
    if (s.ledCount > 0 && double(s.maxResistorPowerMw) > ratedMw * 0.85) {
        s.warnings.append(QStringLiteral("限流电阻峰值功耗约 %1 mW，接近或超出所选 %2 额定功率(%3 mW)，建议改选 1206 封装或降低电流。")
            .arg(s.maxResistorPowerMw)
            .arg(passivePackageName(cfg.passivePackage))
            .arg(int(ratedMw)));
    }
    if (cfg.lightSourceMode == BacklightAssemblyConfig::SmdPoint && cfg.standoffHeightMm < 3.5) {
        s.warnings.append(QStringLiteral("铜柱高度 %1 mm 配贴片点光源易产生局部亮斑，建议 ≥ 4.0 mm 或夹一层匀光膜。")
            .arg(cfg.standoffHeightMm, 0, 'f', 1));
    }
    if (cfg.powerMode == BacklightAssemblyConfig::Usb5V && s.totalCurrentMa > 480) {
        s.warnings.append(QStringLiteral("预计总电流 %1 mA 超过标准 USB 500 mA，请使用 5V/1A+ 供电头或减少灯珠/灯丝数量。")
            .arg(s.totalCurrentMa));
    }
    if (cfg.powerMode == BacklightAssemblyConfig::BatteryLiPo && s.totalCurrentMa > 400) {
        s.warnings.append(QStringLiteral("锂电负载电流约 %1 mA，建议选用 ≥ 800mAh 带保护板聚合物电池以保证续航。")
            .arg(s.totalCurrentMa));
    }

    const QSizeF physMm = resolveBoardPhysicalMm(boardShape, artSize);
    if (cfg.panelizeMode != BacklightAssemblyConfig::DualIndependent) {
        const double panelLong = qMax(physMm.width() * 2.0 + 2.0, physMm.height());
        const double panelShort = qMin(physMm.width() * 2.0 + 2.0, physMm.height());
        const double altLong = qMax(physMm.width(), physMm.height() * 2.0 + 2.0);
        const double altShort = qMin(physMm.width(), physMm.height() * 2.0 + 2.0);
        const double bestMax = qMin(qMax(panelLong, panelShort), qMax(altLong, altShort));
        if (bestMax > 100.0) {
            s.warnings.append(QStringLiteral("双板拼版后尺寸超过 100×100 mm，无法使用免费打样券；建议选「独立双工程(同孔位)」分两券打样。"));
        }
    }

    // 拼接简明中英文摘要
    QStringList colorPartsZh, colorPartsEn;
    const auto colors = allCatalogColors();
    for (int i = 0; i < colors.size(); ++i) {
        if (s.colorCounts[i] > 0) {
            colorPartsZh.append(QStringLiteral("%1×%2").arg(colors[i].nameZh).arg(s.colorCounts[i]));
            colorPartsEn.append(QStringLiteral("%1×%2").arg(colors[i].nameEn).arg(s.colorCounts[i]));
        }
    }
    QString specStrZh, specStrEn;
    if (cfg.lightSourceMode == BacklightAssemblyConfig::SmdPoint) {
        specStrZh = QStringLiteral("贴片 %1 × %2 颗").arg(smdInfo.name).arg(s.ledCount);
        specStrEn = QStringLiteral("SMD %1 × %2").arg(smdInfo.name).arg(s.ledCount);
    } else if (cfg.lightSourceMode == BacklightAssemblyConfig::DiscreteFilament) {
        QStringList fp;
        if (s.fil26Count > 0) fp.append(QStringLiteral("26mm×%1").arg(s.fil26Count));
        if (s.fil38Count > 0) fp.append(QStringLiteral("38mm×%1").arg(s.fil38Count));
        if (s.fil53Count > 0) fp.append(QStringLiteral("53mm×%1").arg(s.fil53Count));
        specStrZh = fp.isEmpty() ? QStringLiteral("灯丝 × 0") : (QStringLiteral("灯丝 ") + fp.join(QStringLiteral(" / ")));
        specStrEn = fp.isEmpty() ? QStringLiteral("Filaments × 0") : (QStringLiteral("Filaments ") + fp.join(QStringLiteral(" / ")));
    } else {
        specStrZh = QStringLiteral("自由灯棒 × %1").arg(s.ledCount);
        specStrEn = QStringLiteral("Free Strips × %1").arg(s.ledCount);
    }

    s.summaryTextZh = QStringLiteral("光源：%1%2\n预计电流：%3 mA（%4V，约 %5 W）%6")
        .arg(specStrZh)
        .arg(colorPartsZh.isEmpty() ? QString() : (QStringLiteral("（") + colorPartsZh.join(QStringLiteral("，")) + QStringLiteral("）")))
        .arg(s.totalCurrentMa)
        .arg(s.supplyVoltageV, 0, 'f', 1)
        .arg(s.totalPowerMw / 1000.0, 0, 'f', 2)
        .arg(s.recommendedResistorOhm > 0
             ? QStringLiteral(" · 推荐限流电阻 %1Ω (%2, 峰值 %3mW)")
                   .arg(s.recommendedResistorOhm)
                   .arg(passivePackageName(cfg.passivePackage))
                   .arg(s.maxResistorPowerMw)
             : QString());

    s.summaryTextEn = QStringLiteral("LEDs: %1%2\nEst. Current: %3 mA (%4V, %5 W)%6")
        .arg(specStrEn)
        .arg(colorPartsEn.isEmpty() ? QString() : (QStringLiteral(" (") + colorPartsEn.join(QStringLiteral(", ")) + QStringLiteral(")")))
        .arg(s.totalCurrentMa)
        .arg(s.supplyVoltageV, 0, 'f', 1)
        .arg(s.totalPowerMw / 1000.0, 0, 'f', 2)
        .arg(s.recommendedResistorOhm > 0
             ? QStringLiteral(" · Series R %1Ω (%2, peak %3mW)")
                   .arg(s.recommendedResistorOhm)
                   .arg(passivePackageName(cfg.passivePackage))
                   .arg(s.maxResistorPowerMw)
             : QString());

    return s;
}

} // namespace BacklightAssembly
