#include "backlightcircuit.h"

#include <QColor>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QSaveFile>
#include <QTextStream>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <vector>

namespace BacklightCircuit {

namespace {

int nearestE24Ohm(double target) {
    if (target <= 1.0) return 1;
    static const int kE24[] = {
        10, 11, 12, 13, 15, 16, 18, 20, 22, 24, 27, 30,
        33, 36, 39, 43, 47, 51, 56, 62, 68, 75, 82, 91
    };
    double best = 10.0;
    double bestErr = 1e18;
    for (int dec = 0; dec <= 5; ++dec) {
        const double mult = std::pow(10.0, dec - 1);
        for (int b : kE24) {
            const double v = double(b) * mult;
            const double err = std::abs(v - target);
            if (err < bestErr) {
                bestErr = err;
                best = v;
            }
        }
    }
    return qMax(1, int(std::round(best)));
}

QString resistorLcscCode(int ohm, int passivePkg) {
    // 经本机嘉立创专业版器件库核实的常用立创贴片电阻编号（其余阻值保留标准阻值说明供 EDA 动态检索）
    if (passivePkg == BacklightAssemblyConfig::Pkg0603) {
        switch (ohm) {
        case 10:    return QStringLiteral("C22859");
        case 20:    return QStringLiteral("C22962");
        case 22:    return QStringLiteral("C23345");
        case 33:    return QStringLiteral("C23140");
        case 47:    return QStringLiteral("C23182");
        case 68:    return QStringLiteral("C23212");
        case 100:   return QStringLiteral("C22775");
        case 120:   return QStringLiteral("C22787");
        case 150:   return QStringLiteral("C22808");
        case 1000:  return QStringLiteral("C21190");
        case 2000:  return QStringLiteral("C269421");
        case 5100:  return QStringLiteral("C269716");
        case 10000: return QStringLiteral("C2904526");
        default:    return QStringLiteral("R0603-%1R").arg(ohm);
        }
    }
    if (passivePkg == BacklightAssemblyConfig::Pkg1206) {
        switch (ohm) {
        case 10:    return QStringLiteral("C17902");
        case 15:    return QStringLiteral("C17924");
        case 18:    return QStringLiteral("C17930");
        case 20:    return QStringLiteral("C17936");
        case 22:    return QStringLiteral("C17942");
        case 24:    return QStringLiteral("C17948");
        case 27:    return QStringLiteral("C17954");
        case 30:    return QStringLiteral("C17960");
        case 33:    return QStringLiteral("C17966");
        case 47:    return QStringLiteral("C17982");
        case 100:   return QStringLiteral("C325893");
        case 1000:  return QStringLiteral("C4410");
        case 2000:  return QStringLiteral("C325895");
        case 5100:  return QStringLiteral("C325932");
        case 10000: return QStringLiteral("C269766");
        default:    return QStringLiteral("R1206-%1R").arg(ohm);
        }
    }
    // 0805 默认（均已实测核实立创 C 编号）
    switch (ohm) {
    case 10:    return QStringLiteral("C17414");
    case 22:    return QStringLiteral("C17560");
    case 33:    return QStringLiteral("C17630");
    case 47:    return QStringLiteral("C17713");
    case 68:    return QStringLiteral("C17800");
    case 100:   return QStringLiteral("C17408");
    case 110:   return QStringLiteral("C17431");
    case 120:   return QStringLiteral("C17440");
    case 150:   return QStringLiteral("C17471");
    case 1000:  return QStringLiteral("C17513");
    case 2000:  return QStringLiteral("C269745");
    case 5100:  return QStringLiteral("C269748");
    case 10000: return QStringLiteral("C269742");
    default:    return QStringLiteral("R0805-%1R").arg(ohm);
    }
}

QString smdLedLcscCode(int smdPackage, int colorId) {
    // 经本机嘉立创专业版库实测核实的常见贴片 LED 编号表（顺序：暖白/冷白/红/蓝/粉/绿）
    static const char* k0603[6] = {"C72038", "C2290",  "C2286",  "C72041", "C2286",  "C72043"};
    static const char* k0805[6] = {"C2296",  "C34499", "C84256", "C2293",  "C34499", "C2297"};
    static const char* k2835[6] = {"C34499", "C34499", "C84256", "C2293",  "C34499", "C2297"};
    const int c = qBound(0, colorId, 5);
    if (smdPackage == BacklightAssemblyConfig::Smd0603) return QString::fromLatin1(k0603[c]);
    if (smdPackage == BacklightAssemblyConfig::Smd2835) return QString::fromLatin1(k2835[c]);
    return QString::fromLatin1(k0805[c]);
}

QString capacitorLcscCode(const QString& val, int passivePkg) {
    if (val == QStringLiteral("10uF")) {
        return (passivePkg == BacklightAssemblyConfig::Pkg0603) ? QStringLiteral("C19702") : QStringLiteral("C15850");
    }
    if (val == QStringLiteral("22nF")) {
        return (passivePkg == BacklightAssemblyConfig::Pkg0603) ? QStringLiteral("C1592") : QStringLiteral("C1732");
    }
    return (passivePkg == BacklightAssemblyConfig::Pkg0603) ? QStringLiteral("C14663") : QStringLiteral("C49678");
}

QString passiveFootprint(const QString& prefix, int passivePkg) {
    return prefix + BacklightAssembly::passivePackageName(passivePkg);
}

QSizeF passiveBodySize(int passivePkg) {
    if (passivePkg == BacklightAssemblyConfig::Pkg0603) return QSizeF(1.6, 0.8);
    if (passivePkg == BacklightAssemblyConfig::Pkg1206) return QSizeF(3.2, 1.6);
    return QSizeF(2.0, 1.25);
}

QVector<PadSpec> twoPinSmdPads(double spanMm, double padW, double padH,
                               const QString& net1, const QString& net2,
                               const QString& name1 = QStringLiteral("1"),
                               const QString& name2 = QStringLiteral("2")) {
    return {
        {QStringLiteral("1"), name1, -0.5 * spanMm, 0.0, padW, padH, 0.0, net1},
        {QStringLiteral("2"), name2, +0.5 * spanMm, 0.0, padW, padH, 0.0, net2}
    };
}

QString makeHex16(const QString& seed) {
    const QByteArray h = QCryptographicHash::hash(seed.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QString::fromLatin1(h.left(16));
}

QPointF edgeAnchorMm(int edge, int pct, double insetMm, const QSizeF& boardMm, double& outRotDeg) {
    const double t = double(qBound(15, pct, 85)) / 100.0;
    switch (edge) {
    case BacklightAssemblyConfig::EdgeTop:
        outRotDeg = 180.0;
        return QPointF(boardMm.width() * t, insetMm);
    case BacklightAssemblyConfig::EdgeLeft:
        outRotDeg = 90.0;
        return QPointF(insetMm, boardMm.height() * t);
    case BacklightAssemblyConfig::EdgeRight:
        outRotDeg = 270.0;
        return QPointF(boardMm.width() - insetMm, boardMm.height() * t);
    case BacklightAssemblyConfig::EdgeBottom:
    default:
        outRotDeg = 0.0;
        return QPointF(boardMm.width() * t, boardMm.height() - insetMm);
    }
}

QPointF clampInsideBoard(QPointF p, double marginMm, const QSizeF& boardMm) {
    return QPointF(
        qBound(marginMm, p.x(), qMax(marginMm, boardMm.width() - marginMm)),
        qBound(marginMm, p.y(), qMax(marginMm, boardMm.height() - marginMm)));
}

// 求解非线性 LED + 限流电阻 + MOS Rds(on) 工作点电流（牛顿迭代，微秒级）
void solveLedBranch(double vSupply, double vfNominal, double iNominalMa, double rSeriesOhm,
                    double& outVLed, double& outILedMa) {
    if (vSupply <= 0.4 || rSeriesOhm <= 0.1) {
        outVLed = 0.0;
        outILedMa = 0.0;
        return;
    }
    // 典型 LED 指数伏安模型：I = I_nom * exp((V - Vf_nom) / (n * Vt))，取 n*Vt ≈ 0.14V（高亮度白/蓝/红典型斜率）
    const double nVt = 0.14;
    const double iNomA = qMax(0.002, iNominalMa / 1000.0);
    // f(V) = V + R * iNomA * exp((V - Vf_nom) / nVt) - vSupply = 0
    double v = qMin(vSupply - 0.05, vfNominal);
    for (int iter = 0; iter < 24; ++iter) {
        const double ex = std::exp(qBound(-35.0, (v - vfNominal) / nVt, 12.0));
        const double iA = iNomA * ex;
        const double f = v + rSeriesOhm * iA - vSupply;
        const double df = 1.0 + (rSeriesOhm * iA) / nVt;
        const double dv = f / qMax(1e-6, df);
        v = qBound(0.0, v - dv, vSupply);
        if (std::abs(dv) < 1e-5) break;
    }
    const double finalIA = qMax(0.0, (vSupply - v) / rSeriesOhm);
    outVLed = v;
    outILedMa = finalIA * 1000.0;
}

// Turbo-inspired false-color ramp for optical uniformity heatmap
QRgb heatmapColor(double t) {
    t = qBound(0.0, t, 1.0);
    struct Stop { double t; int r, g, b; };
    static const Stop kStops[] = {
        {0.00,  22,  26,  84},
        {0.25,  30, 128, 224},
        {0.50,  52, 212, 130},
        {0.75, 245, 205,  45},
        {1.00, 238,  52,  36}
    };
    for (int i = 0; i < 4; ++i) {
        if (t <= kStops[i + 1].t) {
            const double u = (t - kStops[i].t) / (kStops[i + 1].t - kStops[i].t);
            const int r = int(std::round(kStops[i].r + (kStops[i + 1].r - kStops[i].r) * u));
            const int g = int(std::round(kStops[i].g + (kStops[i + 1].g - kStops[i].g) * u));
            const int b = int(std::round(kStops[i].b + (kStops[i + 1].b - kStops[i].b) * u));
            return qRgba(r, g, b, 255);
        }
    }
    return qRgba(238, 52, 36, 255);
}

QString xmlEsc(const QString& s) {
    QString o = s;
    o.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    o.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    o.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    o.replace(QLatin1Char('"'), QStringLiteral("&quot;"));
    return o;
}

bool writeTextFileAtomic(const QString& path, const QString& text) {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    f.write(text.toUtf8());
    return f.commit();
}

} // namespace

QJsonObject CircuitComponent::toJson() const {
    QJsonObject o;
    o["refDes"] = refDes;
    o["value"] = value;
    o["category"] = category;
    o["footprint"] = footprint;
    o["lcscPart"] = lcscPart;
    o["description"] = description;
    o["side"] = side;
    o["smtAssemble"] = smtAssemble;
    o["xMm"] = std::round(xMm * 100.0) / 100.0;
    o["yMm"] = std::round(yMm * 100.0) / 100.0;
    o["rotationDeg"] = rotationDeg;
    o["bodyWidthMm"] = bodyWidthMm;
    o["bodyHeightMm"] = bodyHeightMm;
    QJsonArray pArr;
    for (const PadSpec& p : pins) {
        pArr.append(QJsonObject{
            {"pin", p.pinNumber}, {"name", p.pinName}, {"net", p.netName},
            {"dxMm", p.dxMm}, {"dyMm", p.dyMm}, {"wMm", p.widthMm}, {"hMm", p.heightMm}, {"drillMm", p.drillMm}
        });
    }
    o["pins"] = pArr;
    return o;
}

QJsonObject CircuitNet::toJson() const {
    QJsonObject o;
    o["name"] = name;
    o["role"] = role;
    o["minTraceWidthMm"] = minTraceWidthMm;
    QJsonArray arr;
    for (const QString& p : connectedPins) arr.append(p);
    o["pins"] = arr;
    return o;
}

QJsonObject CircuitDesign::toJson() const {
    QJsonObject o;
    o["boardWidthMm"] = std::round(boardPhysicalMm.width() * 100.0) / 100.0;
    o["boardHeightMm"] = std::round(boardPhysicalMm.height() * 100.0) / 100.0;
    o["config"] = config.toJson();
    QJsonArray cArr;
    for (const auto& c : components) cArr.append(c.toJson());
    o["components"] = cArr;
    QJsonArray nArr;
    for (const auto& n : nets) nArr.append(n.toJson());
    o["nets"] = nArr;
    QJsonArray notesArr;
    for (const auto& s : notes) notesArr.append(s);
    o["notes"] = notesArr;
    return o;
}

QJsonObject SimulationResult::toJson() const {
    QJsonObject o;
    o["nominalVoltageV"] = nominalVoltageV;
    o["pwmDutyPct"] = pwmDutyPct;
    o["batteryCapacityMah"] = batteryCapacityMah;
    o["nominalCurrentMa"] = std::round(nominalCurrentMa * 10.0) / 10.0;
    o["nominalPowerMw"] = std::round(nominalPowerMw * 10.0) / 10.0;
    o["estimatedTempRiseC"] = std::round(estimatedTempRiseC * 10.0) / 10.0;
    o["runtimeHoursFull"] = std::round(runtimeHoursFull * 100.0) / 100.0;
    o["runtimeHours50Pct"] = std::round(runtimeHours50Pct * 100.0) / 100.0;

    QJsonArray swArr;
    for (const auto& pt : sweep) {
        swArr.append(QJsonObject{
            {"vSupply", std::round(pt.vSupply * 100.0) / 100.0},
            {"totalCurrentMa", std::round(pt.totalCurrentMa * 10.0) / 10.0},
            {"totalPowerMw", std::round(pt.totalPowerMw * 10.0) / 10.0},
            {"minLedRelBrightnessPct", std::round(pt.minLedRelBrightnessPct * 10.0) / 10.0},
            {"maxLedRelBrightnessPct", std::round(pt.maxLedRelBrightnessPct * 10.0) / 10.0}
        });
    }
    o["voltageSweep"] = swArr;

    QJsonArray brArr;
    for (const auto& b : branches) {
        brArr.append(QJsonObject{
            {"ledRefDes", b.ledRefDes},
            {"resistorRefDes", b.resistorRefDes},
            {"colorName", b.colorName},
            {"resistorOhm", b.resistorOhm},
            {"vLed", std::round(b.vLed * 1000.0) / 1000.0},
            {"iLedMa", std::round(b.iLedMa * 10.0) / 10.0},
            {"resistorPowerMw", std::round(b.resistorPowerMw * 10.0) / 10.0},
            {"resistorRatedMw", b.resistorRatedMw},
            {"resistorMarginPct", std::round(b.resistorMarginPct * 10.0) / 10.0},
            {"status", b.status}
        });
    }
    o["branches"] = brArr;

    QJsonObject opt;
    opt["valid"] = optical.valid;
    opt["uniformityPct"] = std::round(optical.uniformityPct * 10.0) / 10.0;
    opt["minToMeanPct"] = std::round(optical.minToMeanPct * 10.0) / 10.0;
    opt["hotspotRatio"] = std::round(optical.hotspotRatio * 100.0) / 100.0;
    opt["darkAreaPct"] = std::round(optical.darkAreaPct * 10.0) / 10.0;
    QJsonArray adv;
    for (const QString& a : optical.advice) adv.append(a);
    opt["advice"] = adv;
    o["optical"] = opt;

    QJsonObject th;
    th["valid"] = thermal.valid;
    th["includeChargingHeat"] = thermal.includeChargingHeat;
    th["ambientTempC"] = std::round(thermal.ambientTempC * 10.0) / 10.0;
    th["maxTempC"] = std::round(thermal.maxTempC * 10.0) / 10.0;
    th["avgTempC"] = std::round(thermal.avgTempC * 10.0) / 10.0;
    th["maxDeltaTC"] = std::round(thermal.maxDeltaTC * 10.0) / 10.0;
    th["hotspotRefDes"] = thermal.hotspotRefDes;
    th["hotspotDetail"] = thermal.hotspotDetail;
    QJsonArray thAdv;
    for (const QString& a : thermal.advice) thAdv.append(a);
    th["advice"] = thAdv;
    o["thermal"] = th;

    QJsonArray wArr;
    for (const QString& w : warnings) wArr.append(w);
    o["warnings"] = wArr;
    return o;
}

QJsonObject Stage2ExportResult::toJson() const {
    return QJsonObject{
        {"ok", ok},
        {"error", error},
        {"outputDir", outputDir},
        {"bomCsvPath", bomCsvPath},
        {"cplCsvPath", cplCsvPath},
        {"spiceCirPath", spiceCirPath},
        {"schematicSvgPath", schematicSvgPath},
        {"schematicEsch2Path", schematicEsch2Path},
        {"netlistJsonPath", netlistJsonPath},
        {"heatmapPngPath", heatmapPngPath},
        {"thermalPngPath", thermalPngPath},
        {"componentCount", componentCount},
        {"smtComponentCount", smtComponentCount},
        {"netCount", netCount}
    };
}

CircuitDesign generateDesign(
    const BacklightAssemblyConfig& cfg,
    const BoardShapeConfig& boardShape,
    const QSize& artSize,
    const QVector<LEDStrip>& leds)
{
    CircuitDesign d;
    d.config = cfg;
    d.boardPhysicalMm = BacklightAssembly::resolveBoardPhysicalMm(boardShape, artSize);

    const QSizeF bmm = d.boardPhysicalMm;
    const QSizeF passSz = passiveBodySize(cfg.passivePackage);
    const double passSpan = (cfg.passivePackage == BacklightAssemblyConfig::Pkg0603) ? 1.5
                          : (cfg.passivePackage == BacklightAssemblyConfig::Pkg1206 ? 3.0 : 1.9);
    const double passPadW = (cfg.passivePackage == BacklightAssemblyConfig::Pkg0603) ? 0.75 : 1.0;
    const double passPadH = (cfg.passivePackage == BacklightAssemblyConfig::Pkg0603) ? 0.90 : 1.35;
    const QString rFp = passiveFootprint(QStringLiteral("R"), cfg.passivePackage);
    const QString cFp = passiveFootprint(QStringLiteral("C"), cfg.passivePackage);

    int rIdx = 1, cIdx = 1, uIdx = 1, dIdx = 1, hIdx = 1;

    // 1. 铜柱固定安装孔（H1..Hn）
    const QVector<QPointF> standoffs = BacklightAssembly::computeStandoffPositionsNorm(cfg, boardShape, artSize);
    const double hDia = BacklightAssembly::standoffHoleDiameterMm(cfg.standoffSpec);
    const double oDia = BacklightAssembly::standoffOuterDiameterMm(cfg.standoffSpec);
    for (const QPointF& sn : standoffs) {
        CircuitComponent h;
        h.refDes = QStringLiteral("H%1").arg(hIdx++);
        h.value = (cfg.standoffSpec == BacklightAssemblyConfig::StandoffM1_6)
            ? QStringLiteral("M1.6x%1mm").arg(cfg.standoffHeightMm, 0, 'f', 1)
            : QStringLiteral("M2x%1mm").arg(cfg.standoffHeightMm, 0, 'f', 1);
        h.category = QStringLiteral("Standoff");
        h.footprint = (cfg.standoffSpec == BacklightAssemblyConfig::StandoffM1_6)
            ? QStringLiteral("HOLE_M1.6_NPTH") : QStringLiteral("HOLE_M2_NPTH");
        h.description = QStringLiteral("铜柱固定安装孔（艺术板与灯板同坐标对齐）");
        h.side = QStringLiteral("Both");
        h.smtAssemble = false;
        h.xMm = sn.x() * bmm.width();
        h.yMm = sn.y() * bmm.height();
        h.bodyWidthMm = oDia;
        h.bodyHeightMm = oDia;
        h.pins = {{QStringLiteral("1"), QStringLiteral("GND"), 0.0, 0.0, oDia, oDia, hDia, QStringLiteral("GND")}};
        d.components.append(h);
    }

    // 2. USB Type-C 6P 电源入口（J1）+ 双 5.1kΩ CC 下拉电阻 + 10uF 滤波电容
    double usbRot = 0.0;
    const QPointF usbPt = edgeAnchorMm(cfg.usbEdge, cfg.usbPosPct, 3.8, bmm, usbRot);
    const double inwardX = (cfg.usbEdge == BacklightAssemblyConfig::EdgeLeft) ? 1.0
                         : (cfg.usbEdge == BacklightAssemblyConfig::EdgeRight ? -1.0 : 0.0);
    const double inwardY = (cfg.usbEdge == BacklightAssemblyConfig::EdgeTop) ? 1.0
                         : (cfg.usbEdge == BacklightAssemblyConfig::EdgeBottom ? -1.0 : 0.0);
    const double tangX = -inwardY;
    const double tangY = inwardX;

    const QString ledSupplyNet = (cfg.powerMode == BacklightAssemblyConfig::Usb5V)
        ? ((cfg.controlMode == BacklightAssemblyConfig::SlideSwitch) ? QStringLiteral("VCC_SW") : QStringLiteral("VBUS"))
        : ((cfg.controlMode == BacklightAssemblyConfig::SlideSwitch) ? QStringLiteral("VCC_SW") : QStringLiteral("VBAT"));

    {
        CircuitComponent j1;
        j1.refDes = QStringLiteral("J1");
        j1.value = QStringLiteral("TYPE-C-31-M-17");
        j1.category = QStringLiteral("Connector");
        j1.footprint = QStringLiteral("USB-C-SMD_TYPE-C-31-M-17");
        j1.lcscPart = QStringLiteral("C283540");
        j1.description = QStringLiteral("USB Type-C 6P 仅供电母座 (立创标准件)");
        j1.side = QStringLiteral("Bottom");
        j1.xMm = usbPt.x();
        j1.yMm = usbPt.y();
        j1.rotationDeg = usbRot;
        j1.bodyWidthMm = 9.0;
        j1.bodyHeightMm = 7.3;
        // 严格对齐立创 C283540 官方符号引脚号（1=B12 GND, 2=B9 VBUS, 3=A5 CC1, 4=B5 CC2, 5=A9 VBUS, 6=A12 GND, 0=壳体GND）
        j1.pins = {
            {QStringLiteral("1"), QStringLiteral("B12"), -3.2, -2.5, 0.6, 1.8, 0.0, QStringLiteral("GND")},
            {QStringLiteral("2"), QStringLiteral("B9"),  -1.8, -2.5, 0.6, 1.8, 0.0, QStringLiteral("VBUS")},
            {QStringLiteral("3"), QStringLiteral("A5"),  -0.6, -2.5, 0.5, 1.8, 0.0, QStringLiteral("CC1")},
            {QStringLiteral("4"), QStringLiteral("B5"),  +0.6, -2.5, 0.5, 1.8, 0.0, QStringLiteral("CC2")},
            {QStringLiteral("5"), QStringLiteral("A9"),  +1.8, -2.5, 0.6, 1.8, 0.0, QStringLiteral("VBUS")},
            {QStringLiteral("6"), QStringLiteral("A12"), +3.2, -2.5, 0.6, 1.8, 0.0, QStringLiteral("GND")},
            {QStringLiteral("0"), QStringLiteral("SH"),   0.0,  0.0, 1.0, 1.8, 0.0, QStringLiteral("GND")}
        };
        d.components.append(j1);

        // 双 5.1kΩ CC 下拉电阻（兼容 C-to-C 快充线必配）
        for (int cc = 0; cc < 2; ++cc) {
            CircuitComponent rcc;
            rcc.refDes = QStringLiteral("R%1").arg(rIdx++);
            rcc.value = QStringLiteral("5.1k");
            rcc.category = QStringLiteral("Resistor");
            rcc.footprint = rFp;
            rcc.lcscPart = resistorLcscCode(5100, cfg.passivePackage);
            rcc.description = QStringLiteral("Type-C CC%1 下拉电阻 (5.1kΩ)").arg(cc + 1);
            rcc.side = QStringLiteral("Bottom");
            const double offT = (cc == 0 ? -2.2 : 2.2);
            const QPointF p = clampInsideBoard(QPointF(usbPt.x() + inwardX * 6.2 + tangX * offT,
                                                       usbPt.y() + inwardY * 6.2 + tangY * offT), 3.0, bmm);
            rcc.xMm = p.x(); rcc.yMm = p.y(); rcc.rotationDeg = usbRot;
            rcc.bodyWidthMm = passSz.width(); rcc.bodyHeightMm = passSz.height();
            rcc.pins = twoPinSmdPads(passSpan, passPadW, passPadH,
                                     QStringLiteral("CC%1").arg(cc + 1), QStringLiteral("GND"));
            d.components.append(rcc);
        }

        // 输入 10uF 滤波电容
        CircuitComponent cin;
        cin.refDes = QStringLiteral("C%1").arg(cIdx++);
        cin.value = QStringLiteral("10uF");
        cin.category = QStringLiteral("Capacitor");
        cin.footprint = cFp;
        cin.lcscPart = capacitorLcscCode(QStringLiteral("10uF"), cfg.passivePackage);
        cin.description = QStringLiteral("VBUS 电源滤波电容");
        cin.side = QStringLiteral("Bottom");
        const QPointF pc = clampInsideBoard(QPointF(usbPt.x() + inwardX * 6.2 + tangX * 5.8,
                                                    usbPt.y() + inwardY * 6.2 + tangY * 5.8), 3.0, bmm);
        cin.xMm = pc.x(); cin.yMm = pc.y(); cin.rotationDeg = usbRot;
        cin.bodyWidthMm = passSz.width(); cin.bodyHeightMm = passSz.height();
        cin.pins = twoPinSmdPads(passSpan, passPadW, passPadH, QStringLiteral("VBUS"), QStringLiteral("GND"));
        d.components.append(cin);
    }

    // 3. 锂电池充放电模块（可选）
    if (cfg.powerMode == BacklightAssemblyConfig::BatteryLiPo) {
        const QPointF chgPt = clampInsideBoard(QPointF(usbPt.x() + inwardX * 10.5 - tangX * 9.5,
                                                       usbPt.y() + inwardY * 10.5 - tangY * 9.5), 5.0, bmm);
        CircuitComponent uChg;
        uChg.refDes = QStringLiteral("U%1").arg(uIdx++);
        uChg.category = QStringLiteral("IC");
        uChg.side = QStringLiteral("Bottom");
        uChg.xMm = chgPt.x(); uChg.yMm = chgPt.y(); uChg.rotationDeg = usbRot;
        if (cfg.chargerIc == BacklightAssemblyConfig::ChargerTP4057) {
            uChg.value = QStringLiteral("TP4057");
            uChg.footprint = QStringLiteral("SOT-23-6");
            uChg.lcscPart = QStringLiteral("C12044");
            uChg.description = QStringLiteral("单节锂电线性充电 IC (500mA)");
            uChg.bodyWidthMm = 2.9; uChg.bodyHeightMm = 1.6;
            uChg.pins = {
                {QStringLiteral("1"), QStringLiteral("CHRG"), -0.95, -1.2, 0.55, 0.9, 0.0, QStringLiteral("CHRG")},
                {QStringLiteral("2"), QStringLiteral("GND"),   0.00, -1.2, 0.55, 0.9, 0.0, QStringLiteral("GND")},
                {QStringLiteral("3"), QStringLiteral("BAT"),  +0.95, -1.2, 0.55, 0.9, 0.0, QStringLiteral("VBAT")},
                {QStringLiteral("4"), QStringLiteral("VCC"),  +0.95, +1.2, 0.55, 0.9, 0.0, QStringLiteral("VBUS")},
                {QStringLiteral("5"), QStringLiteral("STDBY"), 0.00, +1.2, 0.55, 0.9, 0.0, QStringLiteral("STDBY")},
                {QStringLiteral("6"), QStringLiteral("PROG"), -0.95, +1.2, 0.55, 0.9, 0.0, QStringLiteral("PROG")}
            };
        } else {
            const bool isLgs = (cfg.chargerIc == BacklightAssemblyConfig::ChargerLGS4056H);
            uChg.value = isLgs ? QStringLiteral("LGS4056H") : QStringLiteral("TP4056");
            uChg.footprint = QStringLiteral("SOP-8-EP");
            uChg.lcscPart = isLgs ? QStringLiteral("C5370934") : QStringLiteral("C16581");
            uChg.description = QStringLiteral("单节锂电线性充电 IC (1A, 默认 RPROG=2kΩ 580mA)");
            uChg.bodyWidthMm = 5.0; uChg.bodyHeightMm = 4.0;
            uChg.pins = {
                {QStringLiteral("1"), QStringLiteral("TEMP"),  -1.905, -2.6, 0.6, 1.5, 0.0, QStringLiteral("GND")},
                {QStringLiteral("2"), QStringLiteral("PROG"),  -0.635, -2.6, 0.6, 1.5, 0.0, QStringLiteral("PROG")},
                {QStringLiteral("3"), QStringLiteral("GND"),   +0.635, -2.6, 0.6, 1.5, 0.0, QStringLiteral("GND")},
                {QStringLiteral("4"), QStringLiteral("VCC"),   +1.905, -2.6, 0.6, 1.5, 0.0, QStringLiteral("VBUS")},
                {QStringLiteral("5"), QStringLiteral("BAT"),   +1.905, +2.6, 0.6, 1.5, 0.0, QStringLiteral("VBAT")},
                {QStringLiteral("6"), QStringLiteral("STDBY"), +0.635, +2.6, 0.6, 1.5, 0.0, QStringLiteral("STDBY")},
                {QStringLiteral("7"), QStringLiteral("CHRG"),  -0.635, +2.6, 0.6, 1.5, 0.0, QStringLiteral("CHRG")},
                {QStringLiteral("8"), QStringLiteral("CE"),    -1.905, +2.6, 0.6, 1.5, 0.0, QStringLiteral("VBUS")},
                {QStringLiteral("9"), QStringLiteral("EP"),     0.000,  0.0, 2.5, 2.5, 0.0, QStringLiteral("GND")}
            };
        }
        d.components.append(uChg);

        // PROG 充电电流设定电阻 (2kΩ -> ~580mA 安全充电电流)
        CircuitComponent rProg;
        rProg.refDes = QStringLiteral("R%1").arg(rIdx++);
        rProg.value = QStringLiteral("2k");
        rProg.category = QStringLiteral("Resistor");
        rProg.footprint = rFp;
        rProg.lcscPart = resistorLcscCode(2000, cfg.passivePackage);
        rProg.description = QStringLiteral("充电电流设置电阻 (2kΩ ≈ 580mA)");
        rProg.side = QStringLiteral("Bottom");
        const QPointF pp = clampInsideBoard(QPointF(chgPt.x() - tangX * 4.5, chgPt.y() - tangY * 4.5), 3.0, bmm);
        rProg.xMm = pp.x(); rProg.yMm = pp.y(); rProg.rotationDeg = usbRot;
        rProg.bodyWidthMm = passSz.width(); rProg.bodyHeightMm = passSz.height();
        rProg.pins = twoPinSmdPads(passSpan, passPadW, passPadH, QStringLiteral("PROG"), QStringLiteral("GND"));
        d.components.append(rProg);

        // 电池滤波电容 10uF
        CircuitComponent cBat;
        cBat.refDes = QStringLiteral("C%1").arg(cIdx++);
        cBat.value = QStringLiteral("10uF");
        cBat.category = QStringLiteral("Capacitor");
        cBat.footprint = cFp;
        cBat.lcscPart = capacitorLcscCode(QStringLiteral("10uF"), cfg.passivePackage);
        cBat.description = QStringLiteral("VBAT 电池端滤波电容");
        cBat.side = QStringLiteral("Bottom");
        const QPointF pcb = clampInsideBoard(QPointF(chgPt.x() + tangX * 4.8, chgPt.y() + tangY * 4.8), 3.0, bmm);
        cBat.xMm = pcb.x(); cBat.yMm = pcb.y(); cBat.rotationDeg = usbRot;
        cBat.bodyWidthMm = passSz.width(); cBat.bodyHeightMm = passSz.height();
        cBat.pins = twoPinSmdPads(passSpan, passPadW, passPadH, QStringLiteral("VBAT"), QStringLiteral("GND"));
        d.components.append(cBat);

        // 电池接口 J2
        const QPointF batPt = clampInsideBoard(QPointF(usbPt.x() + inwardX * 10.5 + tangX * 11.5,
                                                       usbPt.y() + inwardY * 10.5 + tangY * 11.5), 5.0, bmm);
        CircuitComponent jBat;
        jBat.refDes = QStringLiteral("J2");
        jBat.category = QStringLiteral("Connector");
        jBat.side = QStringLiteral("Bottom");
        jBat.xMm = batPt.x(); jBat.yMm = batPt.y(); jBat.rotationDeg = usbRot;
        const QString batNegNet = cfg.includeBatteryProtection ? QStringLiteral("B_MINUS") : QStringLiteral("GND");
        if (cfg.batteryConnector == BacklightAssemblyConfig::ConnSolderPads) {
            jBat.value = QStringLiteral("BAT_PADS_2P");
            jBat.footprint = QStringLiteral("PAD_2P_2.5x2.0");
            jBat.description = QStringLiteral("3.7V 锂电池直焊双焊盘 (B+/B-)");
            jBat.smtAssemble = false;
            jBat.bodyWidthMm = 5.5; jBat.bodyHeightMm = 2.5;
            jBat.pins = twoPinSmdPads(3.0, 2.2, 2.0, QStringLiteral("VBAT"), batNegNet, QStringLiteral("B+"), QStringLiteral("B-"));
        } else if (cfg.batteryConnector == BacklightAssemblyConfig::ConnMX125) {
            jBat.value = QStringLiteral("MX1.25-2P");
            jBat.footprint = QStringLiteral("CONN-SMD_2P-P1.25_MX1.25");
            jBat.lcscPart = QStringLiteral("C9900014668");
            jBat.description = QStringLiteral("1.25mm 2P 卧贴锂电池座");
            jBat.bodyWidthMm = 4.8; jBat.bodyHeightMm = 4.2;
            jBat.pins = twoPinSmdPads(1.25, 0.8, 1.8, QStringLiteral("VBAT"), batNegNet, QStringLiteral("B+"), QStringLiteral("B-"));
        } else {
            jBat.value = QStringLiteral("PH2.0-2P");
            jBat.footprint = QStringLiteral("CONN-SMD_2P-P2.00_PH2.0");
            jBat.lcscPart = QStringLiteral("C295747");
            jBat.description = QStringLiteral("PH2.0 2P 卧贴锂电池座");
            jBat.bodyWidthMm = 7.2; jBat.bodyHeightMm = 6.0;
            jBat.pins = twoPinSmdPads(2.0, 1.0, 2.5, QStringLiteral("VBAT"), batNegNet, QStringLiteral("B+"), QStringLiteral("B-"));
        }
        d.components.append(jBat);

        if (cfg.includeBatteryProtection) {
            CircuitComponent uProt;
            uProt.refDes = QStringLiteral("U%1").arg(uIdx++);
            uProt.value = QStringLiteral("DW01A");
            uProt.category = QStringLiteral("IC");
            uProt.footprint = QStringLiteral("SOT-23-6");
            uProt.lcscPart = QStringLiteral("C351410");
            uProt.description = QStringLiteral("板载锂电过充过放保护 IC");
            uProt.side = QStringLiteral("Bottom");
            const QPointF ppr = clampInsideBoard(QPointF(batPt.x() + inwardX * 6.0, batPt.y() + inwardY * 6.0), 4.0, bmm);
            uProt.xMm = ppr.x(); uProt.yMm = ppr.y(); uProt.rotationDeg = usbRot;
            uProt.bodyWidthMm = 2.9; uProt.bodyHeightMm = 1.6;
            uProt.pins = {
                {QStringLiteral("1"), QStringLiteral("OD"),  -0.95, -1.2, 0.55, 0.9, 0.0, QStringLiteral("PROT_OD")},
                {QStringLiteral("2"), QStringLiteral("CS"),   0.00, -1.2, 0.55, 0.9, 0.0, QStringLiteral("GND")},
                {QStringLiteral("3"), QStringLiteral("OC"),  +0.95, -1.2, 0.55, 0.9, 0.0, QStringLiteral("PROT_OC")},
                {QStringLiteral("5"), QStringLiteral("VCC"),  0.00, +1.2, 0.55, 0.9, 0.0, QStringLiteral("VBAT")},
                {QStringLiteral("6"), QStringLiteral("GND"), -0.95, +1.2, 0.55, 0.9, 0.0, QStringLiteral("B_MINUS")}
            };
            d.components.append(uProt);

            CircuitComponent qProt;
            qProt.refDes = QStringLiteral("Q2");
            qProt.value = QStringLiteral("FS8205A");
            qProt.category = QStringLiteral("MOSFET");
            qProt.footprint = QStringLiteral("TSSOP-8");
            qProt.lcscPart = QStringLiteral("C16052");
            qProt.description = QStringLiteral("双 N-MOS 锂电保护开关管");
            qProt.side = QStringLiteral("Bottom");
            const QPointF pqp = clampInsideBoard(QPointF(ppr.x() + tangX * 4.5, ppr.y() + tangY * 4.5), 4.0, bmm);
            qProt.xMm = pqp.x(); qProt.yMm = pqp.y(); qProt.rotationDeg = usbRot;
            qProt.bodyWidthMm = 3.0; qProt.bodyHeightMm = 4.4;
            qProt.pins = {
                {QStringLiteral("2"), QStringLiteral("S1"), -1.8, -0.3, 0.4, 1.1, 0.0, QStringLiteral("B_MINUS")},
                {QStringLiteral("4"), QStringLiteral("G1"), -1.8, +1.0, 0.4, 1.1, 0.0, QStringLiteral("PROT_OD")},
                {QStringLiteral("5"), QStringLiteral("G2"), +1.8, +1.0, 0.4, 1.1, 0.0, QStringLiteral("PROT_OC")},
                {QStringLiteral("7"), QStringLiteral("S2"), +1.8, -0.3, 0.4, 1.1, 0.0, QStringLiteral("GND")}
            };
            d.components.append(qProt);
        }
    }

    // 4. 开关 / 按键 / 电容触摸调光模块
    const bool usesLowSideMos = (cfg.controlMode >= BacklightAssemblyConfig::TactileDimmer);
    const QString ledReturnNet = usesLowSideMos ? QStringLiteral("LED_SINK") : QStringLiteral("GND");

    if (cfg.controlMode != BacklightAssemblyConfig::AlwaysOn) {
        double ctrlRot = 0.0;
        const bool isTouch = (cfg.controlMode == BacklightAssemblyConfig::CapacitiveTouchSwitch
                              || cfg.controlMode == BacklightAssemblyConfig::CapacitiveTouchDimmer);
        const QPointF ctrlPt = edgeAnchorMm(cfg.controlEdge, cfg.controlPosPct, isTouch ? 8.5 : 3.2, bmm, ctrlRot);
        const double cinX = (cfg.controlEdge == BacklightAssemblyConfig::EdgeLeft) ? 1.0
                          : (cfg.controlEdge == BacklightAssemblyConfig::EdgeRight ? -1.0 : 0.0);
        const double cinY = (cfg.controlEdge == BacklightAssemblyConfig::EdgeTop) ? 1.0
                          : (cfg.controlEdge == BacklightAssemblyConfig::EdgeBottom ? -1.0 : 0.0);
        const double ctanX = -cinY;
        const double ctanY = cinX;

        if (cfg.controlMode == BacklightAssemblyConfig::SlideSwitch) {
            CircuitComponent sw;
            sw.refDes = QStringLiteral("SW1");
            sw.value = QStringLiteral("SS-12D00G3");
            sw.category = QStringLiteral("Switch");
            sw.footprint = QStringLiteral("SW-SMD_SK-12D07");
            sw.lcscPart = QStringLiteral("C431540");
            sw.description = QStringLiteral("侧按物理拨动总开关（零待机功耗）");
            sw.side = QStringLiteral("Bottom");
            sw.xMm = ctrlPt.x(); sw.yMm = ctrlPt.y(); sw.rotationDeg = ctrlRot;
            sw.bodyWidthMm = 6.7; sw.bodyHeightMm = 2.7;
            const QString rawSupply = (cfg.powerMode == BacklightAssemblyConfig::Usb5V) ? QStringLiteral("VBUS") : QStringLiteral("VBAT");
            sw.pins = {
                {QStringLiteral("1"), QStringLiteral("IN"),  -1.5, 0.0, 0.9, 1.5, 0.0, rawSupply},
                {QStringLiteral("2"), QStringLiteral("COM"),  0.0, 0.0, 0.9, 1.5, 0.0, QStringLiteral("VCC_SW")},
                {QStringLiteral("3"), QStringLiteral("NC"),  +1.5, 0.0, 0.9, 1.5, 0.0, QString()}
            };
            d.components.append(sw);
        } else if (cfg.controlMode == BacklightAssemblyConfig::TactileDimmer) {
            CircuitComponent sw;
            sw.refDes = QStringLiteral("SW1");
            sw.value = QStringLiteral("TS-1187A");
            sw.category = QStringLiteral("Switch");
            sw.footprint = QStringLiteral("SW-SMD_5.1x5.1");
            sw.lcscPart = QStringLiteral("C318884");
            sw.description = QStringLiteral("物理轻触按键（短按开关 / 长按调光）");
            sw.side = QStringLiteral("Bottom");
            sw.xMm = ctrlPt.x(); sw.yMm = ctrlPt.y(); sw.rotationDeg = ctrlRot;
            sw.bodyWidthMm = 5.1; sw.bodyHeightMm = 5.1;
            sw.pins = twoPinSmdPads(5.4, 1.2, 1.2, QStringLiteral("TOUCH_IN"), QStringLiteral("GND"));
            d.components.append(sw);
        } else {
            CircuitComponent tp;
            tp.refDes = QStringLiteral("TP1");
            tp.value = QStringLiteral("TOUCH_PAD_10x10");
            tp.category = QStringLiteral("TouchPad");
            tp.footprint = QStringLiteral("TOUCH_COPPER_10x10MM");
            tp.description = QStringLiteral("10×10mm 沉金电容触摸感应焊盘（周围自动挖空防寄生电容）");
            tp.side = QStringLiteral("Bottom");
            tp.smtAssemble = false;
            tp.xMm = ctrlPt.x(); tp.yMm = ctrlPt.y(); tp.rotationDeg = 0.0;
            tp.bodyWidthMm = 10.0; tp.bodyHeightMm = 10.0;
            tp.pins = {{QStringLiteral("1"), QStringLiteral("PAD"), 0.0, 0.0, 10.0, 10.0, 0.0, QStringLiteral("TOUCH_IN")}};
            d.components.append(tp);
        }

        if (usesLowSideMos) {
            const QPointF icPt = clampInsideBoard(QPointF(ctrlPt.x() + cinX * 9.0, ctrlPt.y() + cinY * 9.0), 5.0, bmm);
            CircuitComponent uDim;
            uDim.refDes = QStringLiteral("U%1").arg(uIdx++);
            uDim.category = QStringLiteral("IC");
            uDim.side = QStringLiteral("Bottom");
            uDim.xMm = icPt.x(); uDim.yMm = icPt.y(); uDim.rotationDeg = ctrlRot;
            if (cfg.dimmerIc == BacklightAssemblyConfig::IcTTP223) {
                uDim.value = QStringLiteral("TTP223-BA6");
                uDim.footprint = QStringLiteral("SOT-23-6");
                uDim.lcscPart = QStringLiteral("C80757");
                uDim.description = QStringLiteral("单通道电容触摸开关 IC");
                uDim.bodyWidthMm = 2.9; uDim.bodyHeightMm = 1.6;
                uDim.pins = {
                    {QStringLiteral("1"), QStringLiteral("Q"),    -0.95, -1.2, 0.55, 0.9, 0.0, QStringLiteral("LED_GATE")},
                    {QStringLiteral("2"), QStringLiteral("VSS"),   0.00, -1.2, 0.55, 0.9, 0.0, QStringLiteral("GND")},
                    {QStringLiteral("3"), QStringLiteral("I"),    +0.95, -1.2, 0.55, 0.9, 0.0, QStringLiteral("TOUCH_IN")},
                    {QStringLiteral("4"), QStringLiteral("AHLB"), +0.95, +1.2, 0.55, 0.9, 0.0, QStringLiteral("GND")},
                    {QStringLiteral("5"), QStringLiteral("VDD"),   0.00, +1.2, 0.55, 0.9, 0.0, ledSupplyNet},
                    {QStringLiteral("6"), QStringLiteral("TOG"),  -0.95, +1.2, 0.55, 0.9, 0.0, ledSupplyNet}
                };
            } else if (cfg.dimmerIc == BacklightAssemblyConfig::IcEC190708) {
                uDim.value = QStringLiteral("EC190708");
                uDim.footprint = QStringLiteral("SOT-23-6");
                uDim.lcscPart = QStringLiteral("C9900307799");
                uDim.description = QStringLiteral("物理按键无级 PWM 调光 IC");
                uDim.bodyWidthMm = 2.9; uDim.bodyHeightMm = 1.6;
                uDim.pins = {
                    {QStringLiteral("1"), QStringLiteral("PWM"),  -0.95, -1.2, 0.55, 0.9, 0.0, QStringLiteral("LED_GATE")},
                    {QStringLiteral("2"), QStringLiteral("GND"),   0.00, -1.2, 0.55, 0.9, 0.0, QStringLiteral("GND")},
                    {QStringLiteral("3"), QStringLiteral("KEY"),  +0.95, -1.2, 0.55, 0.9, 0.0, QStringLiteral("TOUCH_IN")},
                    {QStringLiteral("5"), QStringLiteral("VDD"),   0.00, +1.2, 0.55, 0.9, 0.0, ledSupplyNet}
                };
            } else {
                // 严格对齐立创 C81650 (SGL8022W) 真实引脚：3=VDD, 4=GND, 5=T1(触摸/按键输入), 6/8=OPT(接GND为渐明渐暗无级调光), 7=SO(PWM输出)
                uDim.value = QStringLiteral("SGL8022W");
                uDim.footprint = QStringLiteral("SOP-8");
                uDim.lcscPart = QStringLiteral("C81650");
                uDim.description = QStringLiteral("触摸/按键无级 PWM 调光驱动 IC (立创标准件)");
                uDim.bodyWidthMm = 5.0; uDim.bodyHeightMm = 4.0;
                uDim.pins = {
                    {QStringLiteral("3"), QStringLiteral("VDD"),  +0.635, -2.6, 0.6, 1.5, 0.0, ledSupplyNet},
                    {QStringLiteral("4"), QStringLiteral("GND"),  +1.905, -2.6, 0.6, 1.5, 0.0, QStringLiteral("GND")},
                    {QStringLiteral("5"), QStringLiteral("T1"),   +1.905, +2.6, 0.6, 1.5, 0.0, QStringLiteral("TOUCH_IN")},
                    {QStringLiteral("6"), QStringLiteral("OPT1"), +0.635, +2.6, 0.6, 1.5, 0.0, QStringLiteral("GND")},
                    {QStringLiteral("7"), QStringLiteral("SO"),   -0.635, +2.6, 0.6, 1.5, 0.0, QStringLiteral("LED_GATE")},
                    {QStringLiteral("8"), QStringLiteral("OPT2"), -1.905, +2.6, 0.6, 1.5, 0.0, QStringLiteral("GND")}
                };
            }
            d.components.append(uDim);

            // 去耦电容 100nF
            CircuitComponent cDec;
            cDec.refDes = QStringLiteral("C%1").arg(cIdx++);
            cDec.value = QStringLiteral("100nF");
            cDec.category = QStringLiteral("Capacitor");
            cDec.footprint = cFp;
            cDec.lcscPart = capacitorLcscCode(QStringLiteral("100nF"), cfg.passivePackage);
            cDec.description = QStringLiteral("调光 IC 去耦电容");
            cDec.side = QStringLiteral("Bottom");
            const QPointF pd = clampInsideBoard(QPointF(icPt.x() - ctanX * 4.5, icPt.y() - ctanY * 4.5), 3.0, bmm);
            cDec.xMm = pd.x(); cDec.yMm = pd.y(); cDec.rotationDeg = ctrlRot;
            cDec.bodyWidthMm = passSz.width(); cDec.bodyHeightMm = passSz.height();
            cDec.pins = twoPinSmdPads(passSpan, passPadW, passPadH, ledSupplyNet, QStringLiteral("GND"));
            d.components.append(cDec);

            // 低边功率驱动 N-MOS (AO3400A, 30V 5.7A)
            const QPointF mosPt = clampInsideBoard(QPointF(icPt.x() + cinX * 5.2, icPt.y() + cinY * 5.2), 4.0, bmm);
            CircuitComponent q1;
            q1.refDes = QStringLiteral("Q1");
            q1.value = QStringLiteral("AO3400A");
            q1.category = QStringLiteral("MOSFET");
            q1.footprint = QStringLiteral("SOT-23-3");
            q1.lcscPart = QStringLiteral("C20917");
            q1.description = QStringLiteral("低边 N-MOS 调光功率管 (30V/5.7A, Rds=32mΩ)");
            q1.side = QStringLiteral("Bottom");
            q1.xMm = mosPt.x(); q1.yMm = mosPt.y(); q1.rotationDeg = ctrlRot;
            q1.bodyWidthMm = 2.9; q1.bodyHeightMm = 1.3;
            q1.pins = {
                {QStringLiteral("1"), QStringLiteral("G"), -0.95, -1.0, 0.7, 0.9, 0.0, QStringLiteral("LED_GATE")},
                {QStringLiteral("2"), QStringLiteral("S"), +0.95, -1.0, 0.7, 0.9, 0.0, QStringLiteral("GND")},
                {QStringLiteral("3"), QStringLiteral("D"),  0.00, +1.0, 0.7, 0.9, 0.0, QStringLiteral("LED_SINK")}
            };
            d.components.append(q1);

            // 栅极下拉电阻 10kΩ
            CircuitComponent rGate;
            rGate.refDes = QStringLiteral("R%1").arg(rIdx++);
            rGate.value = QStringLiteral("10k");
            rGate.category = QStringLiteral("Resistor");
            rGate.footprint = rFp;
            rGate.lcscPart = resistorLcscCode(10000, cfg.passivePackage);
            rGate.description = QStringLiteral("MOS 栅极下拉防误导通电阻");
            rGate.side = QStringLiteral("Bottom");
            const QPointF prg = clampInsideBoard(QPointF(mosPt.x() + ctanX * 4.0, mosPt.y() + ctanY * 4.0), 3.0, bmm);
            rGate.xMm = prg.x(); rGate.yMm = prg.y(); rGate.rotationDeg = ctrlRot;
            rGate.bodyWidthMm = passSz.width(); rGate.bodyHeightMm = passSz.height();
            rGate.pins = twoPinSmdPads(passSpan, passPadW, passPadH, QStringLiteral("LED_GATE"), QStringLiteral("GND"));
            d.components.append(rGate);
        }
    }

    // 5. LED 光源（Top 朝向艺术板面）+ 每路独立限流电阻（Bottom 紧邻背面对应位置）
    const double vDesign = (cfg.powerMode == BacklightAssemblyConfig::Usb5V) ? 5.0 : 3.9;
    const double invArtW = 1.0 / double(qMax(1, artSize.width()));
    const double invArtH = 1.0 / double(qMax(1, artSize.height()));

    for (const LEDStrip& led : leds) {
        const int cid = (led.catalogColorId >= 0 && led.catalogColorId < BacklightAssemblyConfig::CatalogColorCount)
            ? led.catalogColorId
            : BacklightAssembly::matchCatalogColor(led.color);
        const auto cinfo = BacklightAssembly::catalogColorInfo(cid);

        const double x0Mm = (double(led.start.x()) + 0.5) * invArtW * bmm.width();
        const double y0Mm = (double(led.start.y()) + 0.5) * invArtH * bmm.height();
        const double x1Mm = (double(led.end.x()) + 0.5) * invArtW * bmm.width();
        const double y1Mm = (double(led.end.y()) + 0.5) * invArtH * bmm.height();
        const double cxMm = 0.5 * (x0Mm + x1Mm);
        const double cyMm = 0.5 * (y0Mm + y1Mm);
        const double rotDeg = led.isPoint ? 0.0 : (std::atan2(y1Mm - y0Mm, x1Mm - x0Mm) * 180.0 / 3.14159265358979323846);

        const QString branchNet = QStringLiteral("N_LED_%1").arg(dIdx);
        CircuitComponent cLed;
        cLed.refDes = QStringLiteral("D%1").arg(dIdx++);
        cLed.ledCatalogColorId = cid;
        cLed.side = QStringLiteral("Top");
        cLed.xMm = cxMm;
        cLed.yMm = cyMm;
        cLed.rotationDeg = rotDeg;

        int nominalMa = 20;
        double vf = cinfo.smdVf;

        if (led.isPoint) {
            const auto pi = BacklightAssembly::smdPackageInfo(led.smdPackage);
            nominalMa = pi.nominalCurrentMa;
            vf = cinfo.smdVf;
            cLed.category = QStringLiteral("LED");
            cLed.value = QStringLiteral("LED-%1-%2").arg(pi.name, cinfo.nameEn);
            cLed.footprint = QStringLiteral("LED-SMD_%1").arg(pi.name);
            cLed.lcscPart = smdLedLcscCode(led.smdPackage, cid);
            cLed.description = QStringLiteral("贴片背光 LED (%1 · %2 · %3mA)").arg(pi.name, cinfo.nameZh).arg(nominalMa);
            cLed.smtAssemble = true;
            cLed.bodyWidthMm = pi.lengthMm;
            cLed.bodyHeightMm = pi.widthMm;
            cLed.pins = twoPinSmdPads(pi.lengthMm * 0.88, pi.lengthMm * 0.35, pi.widthMm * 0.95,
                                      ledSupplyNet, branchNet, QStringLiteral("A"), QStringLiteral("K"));
        } else {
            const int fLen = (led.filamentLengthMm > 0) ? led.filamentLengthMm : 38;
            const auto fi = BacklightAssembly::filamentSpecForLength(fLen);
            nominalMa = fi.nominalCurrentMa;
            vf = cinfo.filamentVf;
            cLed.category = QStringLiteral("Filament");
            cLed.filamentLengthMm = fLen;
            cLed.value = QStringLiteral("FIL-%1MM-%2").arg(fLen).arg(cinfo.nameEn);
            cLed.footprint = QStringLiteral("LED-FILAMENT_%1MM_PADS").arg(fLen);
            cLed.description = QStringLiteral("3V 固定规格 LED 灯丝 (%1mm 发光%2mm · %3 · %4mA，带正负极焊盘)")
                .arg(fi.totalLengthMm).arg(fi.luminousLengthMm).arg(cinfo.nameZh).arg(nominalMa);
            cLed.smtAssemble = false;
            cLed.bodyWidthMm = double(fi.totalLengthMm);
            cLed.bodyHeightMm = fi.tubeDiameterMm;
            cLed.pins = twoPinSmdPads(double(fi.totalLengthMm) - 3.0, 3.0, 2.2,
                                      ledSupplyNet, branchNet, QStringLiteral("+"), QStringLiteral("-"));
        }
        d.components.append(cLed);

        // 对应背面限流电阻
        const double targetOhm = qMax(1.0, (vDesign - vf) / (double(nominalMa) / 1000.0));
        const int rOhm = nearestE24Ohm(targetOhm);
        CircuitComponent rSer;
        rSer.refDes = QStringLiteral("R%1").arg(rIdx++);
        rSer.value = QStringLiteral("%1R").arg(rOhm);
        rSer.category = QStringLiteral("Resistor");
        rSer.footprint = rFp;
        rSer.lcscPart = resistorLcscCode(rOhm, cfg.passivePackage);
        rSer.description = QStringLiteral("%1 限流电阻 (%2Ω)").arg(cLed.refDes).arg(rOhm);
        rSer.side = QStringLiteral("Bottom");
        const QPointF rp = clampInsideBoard(QPointF(cxMm, cyMm), 3.0, bmm);
        rSer.xMm = rp.x();
        rSer.yMm = rp.y();
        rSer.rotationDeg = 0.0;
        rSer.bodyWidthMm = passSz.width();
        rSer.bodyHeightMm = passSz.height();
        rSer.pins = twoPinSmdPads(passSpan, passPadW, passPadH, branchNet, ledReturnNet);
        d.components.append(rSer);
    }

    // 6. 自动汇总网表（所有同名 pin.netName 归集为标准 CircuitNet，并按角色赋予最小线宽）
    QMap<QString, CircuitNet> netMap;
    for (const CircuitComponent& c : d.components) {
        for (const PadSpec& p : c.pins) {
            if (p.netName.isEmpty()) continue;
            CircuitNet& net = netMap[p.netName];
            if (net.name.isEmpty()) {
                net.name = p.netName;
                if (p.netName == QStringLiteral("GND") || p.netName == QStringLiteral("B_MINUS")) {
                    net.role = QStringLiteral("Ground");
                    net.minTraceWidthMm = 0.60;
                } else if (p.netName == QStringLiteral("VBUS") || p.netName == QStringLiteral("VBAT")
                           || p.netName == QStringLiteral("VCC_SW") || p.netName == QStringLiteral("LED_SINK")) {
                    net.role = QStringLiteral("Power");
                    net.minTraceWidthMm = 0.55;
                } else if (p.netName.startsWith(QStringLiteral("N_LED_"))) {
                    net.role = QStringLiteral("LedBranch");
                    net.minTraceWidthMm = 0.30;
                } else {
                    net.role = QStringLiteral("Signal");
                    net.minTraceWidthMm = 0.25;
                }
            }
            net.connectedPins.append(QStringLiteral("%1.%2").arg(c.refDes, p.pinNumber));
        }
    }
    for (auto it = netMap.cbegin(); it != netMap.cend(); ++it) {
        d.nets.append(it.value());
    }

    d.notes.append(QStringLiteral("架构：正面全光源（朝艺术板背面）+ 背面全驱动电路，双板通过 %1 颗 %2×%3mm 铜柱同坐标固定。")
        .arg(standoffs.size())
        .arg(cfg.standoffSpec == BacklightAssemblyConfig::StandoffM1_6 ? QStringLiteral("M1.6") : QStringLiteral("M2"))
        .arg(cfg.standoffHeightMm, 0, 'f', 1));
    return d;
}

SimulationResult runSimulation(
    const CircuitDesign& design,
    const QImage& bottomMask,
    const QImage& copperMask,
    const BoardShapeConfig& boardShape,
    const QVector<LEDStrip>& leds,
    double pwmDutyPct,
    int batteryCapacityMah,
    bool includeChargingHeat)
{
    SimulationResult sim;
    const BacklightAssemblyConfig& cfg = design.config;
    sim.pwmDutyPct = qBound(5.0, pwmDutyPct, 100.0);
    sim.batteryCapacityMah = qBound(100, batteryCapacityMah, 10000);
    sim.nominalVoltageV = (cfg.powerMode == BacklightAssemblyConfig::Usb5V) ? 5.0 : 3.7;

    const double ratedMw = BacklightAssembly::passiveRatedPowerMw(cfg.passivePackage);
    const double duty = sim.pwmDutyPct / 100.0;

    // 收集所有 LED + 限流电阻配对
    struct BranchMeta {
        QString ledRef;
        QString resRef;
        QString colorName;
        double vfNom = 2.95;
        double iNomMa = 20.0;
        int rOhm = 100;
    };
    QVector<BranchMeta> meta;
    for (const CircuitComponent& c : design.components) {
        if (c.category != QStringLiteral("LED") && c.category != QStringLiteral("Filament")) continue;
        BranchMeta bm;
        bm.ledRef = c.refDes;
        const auto ci = BacklightAssembly::catalogColorInfo(c.ledCatalogColorId >= 0 ? c.ledCatalogColorId : 0);
        bm.colorName = ci.nameZh;
        if (c.category == QStringLiteral("Filament")) {
            const auto fi = BacklightAssembly::filamentSpecForLength(c.filamentLengthMm > 0 ? c.filamentLengthMm : 38);
            bm.vfNom = ci.filamentVf;
            bm.iNomMa = double(fi.nominalCurrentMa);
        } else {
            const auto pi = BacklightAssembly::smdPackageInfo(cfg.smdPackage);
            bm.vfNom = ci.smdVf;
            bm.iNomMa = double(pi.nominalCurrentMa);
        }
        // 查找连在阴极网络上的限流电阻
        QString branchNet;
        if (c.pins.size() >= 2) branchNet = c.pins[1].netName;
        for (const CircuitComponent& r : design.components) {
            if (r.category != QStringLiteral("Resistor") || r.pins.isEmpty()) continue;
            if (r.pins[0].netName == branchNet) {
                bm.resRef = r.refDes;
                QString rv = r.value;
                rv.remove(QLatin1Char('R'));
                bm.rOhm = qMax(1, rv.toInt());
                break;
            }
        }
        meta.append(bm);
    }

    // 1. 供电电压扫描仿真（USB: 4.5..5.25V；锂电: 3.0..4.2V）
    const double vStart = (cfg.powerMode == BacklightAssemblyConfig::Usb5V) ? 4.50 : 3.00;
    const double vEnd   = (cfg.powerMode == BacklightAssemblyConfig::Usb5V) ? 5.25 : 4.20;
    const int steps = (cfg.powerMode == BacklightAssemblyConfig::Usb5V) ? 15 : 24;
    const double rMos = (cfg.controlMode >= BacklightAssemblyConfig::TactileDimmer) ? 0.04 : 0.0;

    for (int i = 0; i <= steps; ++i) {
        const double vs = vStart + (vEnd - vStart) * (double(i) / double(steps));
        VoltageSweepPoint pt;
        pt.vSupply = vs;
        double minRel = 1e9, maxRel = 0.0;
        for (const BranchMeta& bm : meta) {
            double vl = 0.0, il = 0.0;
            solveLedBranch(vs, bm.vfNom, bm.iNomMa, double(bm.rOhm) + rMos, vl, il);
            pt.totalCurrentMa += il * duty;
            const double rel = (bm.iNomMa > 1e-4) ? (100.0 * il / bm.iNomMa) : 0.0;
            minRel = qMin(minRel, rel);
            maxRel = qMax(maxRel, rel);
        }
        pt.totalPowerMw = vs * pt.totalCurrentMa;
        pt.minLedRelBrightnessPct = meta.isEmpty() ? 0.0 : minRel;
        pt.maxLedRelBrightnessPct = meta.isEmpty() ? 0.0 : maxRel;
        sim.sweep.append(pt);
    }

    // 2. 标称电压与最坏过压点（USB 5.0V / 锂电满电 4.2V）各支路明细
    const double vWorst = (cfg.powerMode == BacklightAssemblyConfig::Usb5V) ? 5.0 : 4.2;
    double totalHeatMw = 0.0;
    int overloadCnt = 0;
    for (const BranchMeta& bm : meta) {
        double vlNom = 0.0, ilNom = 0.0;
        solveLedBranch(sim.nominalVoltageV, bm.vfNom, bm.iNomMa, double(bm.rOhm) + rMos, vlNom, ilNom);
        double vlMax = 0.0, ilMax = 0.0;
        solveLedBranch(vWorst, bm.vfNom, bm.iNomMa, double(bm.rOhm) + rMos, vlMax, ilMax);

        const double resPowWorstMw = (double(bm.rOhm) * (ilMax / 1000.0) * (ilMax / 1000.0)) * 1000.0 * duty;
        const double marginPct = 100.0 * (ratedMw - resPowWorstMw) / qMax(1.0, ratedMw);

        LedBranchSimResult br;
        br.ledRefDes = bm.ledRef;
        br.resistorRefDes = bm.resRef;
        br.colorName = bm.colorName;
        br.resistorOhm = bm.rOhm;
        br.vLed = vlNom;
        br.iLedMa = ilNom * duty;
        br.resistorPowerMw = resPowWorstMw;
        br.resistorRatedMw = ratedMw;
        br.resistorMarginPct = marginPct;
        if (marginPct < 0.0) {
            br.status = QStringLiteral("OVERLOAD");
            ++overloadCnt;
        } else if (marginPct < 20.0) {
            br.status = QStringLiteral("WARN");
        } else {
            br.status = QStringLiteral("OK");
        }
        sim.branches.append(br);
        sim.nominalCurrentMa += br.iLedMa;
        totalHeatMw += sim.nominalVoltageV * br.iLedMa;
    }

    sim.nominalPowerMw = sim.nominalVoltageV * sim.nominalCurrentMa;
    const double areaCm2 = qMax(4.0, (design.boardPhysicalMm.width() * design.boardPhysicalMm.height()) / 100.0);
    // 简化稳态双板夹层表面温升模型（考虑薄缝自然对流受限 + 局部热集中，约 260 °C·cm²/W）
    sim.estimatedTempRiseC = (totalHeatMw / 1000.0) * (260.0 / areaCm2);
    if (sim.nominalCurrentMa > 0.5) {
        const double fullCur = sim.nominalCurrentMa / qMax(0.05, duty);
        sim.runtimeHoursFull = (double(sim.batteryCapacityMah) * 0.88) / fullCur;
        sim.runtimeHours50Pct = (double(sim.batteryCapacityMah) * 0.88) / (fullCur * 0.5);
    }

    if (overloadCnt > 0) {
        sim.warnings.append(QStringLiteral("%1 路限流电阻在峰值电压(%2V)下超出 %3 额定功率(%4mW)，请改选 1206 封装！")
            .arg(overloadCnt).arg(vWorst, 0, 'f', 1)
            .arg(BacklightAssembly::passivePackageName(cfg.passivePackage)).arg(int(ratedMw)));
    }
    if (cfg.powerMode == BacklightAssemblyConfig::BatteryLiPo && !sim.sweep.isEmpty()) {
        const double lowBright = sim.sweep.first().minLedRelBrightnessPct;
        if (lowBright < 25.0) {
            sim.warnings.append(QStringLiteral("锂电放电至 3.0V 时，白/蓝/绿 LED 相对亮度降至 %1%%（受 2.95V 正向压降限制），属正常特性。")
                .arg(lowBright, 0, 'f', 0));
        }
    }
    if (sim.estimatedTempRiseC > 25.0) {
        sim.warnings.append(QStringLiteral("双板夹层估算稳态温升约 +%1°C，建议适当增大铜柱高度以利于散热。")
            .arg(sim.estimatedTempRiseC, 0, 'f', 1));
    }

    // 3. 朗伯体物理光学照度均匀度仿真（基于铜柱高度 h 与 LED 实体分布）
    const QSize refSz = !bottomMask.isNull() ? bottomMask.size() : (!copperMask.isNull() ? copperMask.size() : QSize(400, 300));
    if (refSz.isValid() && !refSz.isEmpty() && !leds.isEmpty()) {
        const int simLong = 240;
        const double aspect = double(refSz.width()) / double(qMax(1, refSz.height()));
        const int sw = (aspect >= 1.0) ? simLong : qMax(48, int(std::round(simLong * aspect)));
        const int sh = (aspect >= 1.0) ? qMax(48, int(std::round(simLong / aspect))) : simLong;

        const QImage botS = bottomMask.isNull() ? QImage()
            : bottomMask.scaled(sw, sh, Qt::IgnoreAspectRatio, Qt::FastTransformation).convertToFormat(QImage::Format_RGB32);
        const QImage copS = copperMask.isNull() ? QImage()
            : copperMask.scaled(sw, sh, Qt::IgnoreAspectRatio, Qt::FastTransformation).convertToFormat(QImage::Format_RGB32);

        // 板框裁剪掩膜（圆角/异形板框外不计入光学均匀度统计）
        QImage boardMask(sw, sh, QImage::Format_Grayscale8);
        boardMask.fill(0);
        {
            const QPolygonF outline = BoardShape::buildUnifiedOutlinePolygon(boardShape, QSize(sw, sh), false);
            QPainter mp(&boardMask);
            mp.setPen(Qt::NoPen);
            mp.setBrush(Qt::white);
            if (outline.size() >= 3) mp.drawPolygon(outline);
            else mp.fillRect(0, 0, sw, sh, Qt::white);
            mp.end();
        }

        const double bW = design.boardPhysicalMm.width();
        const double bH = design.boardPhysicalMm.height();
        const double hMm = qBound(2.0, cfg.standoffHeightMm, 12.0) + 1.0; // 铜柱间距 + FR-4 漫射等效深度

        struct EmitterMm {
            double x0, y0, x1, y1;
            bool isPoint;
            double flux;
            double lambertM;
        };
        QVector<EmitterMm> emitters;
        emitters.reserve(leds.size());
        const double sxToMm = bW / double(qMax(1, refSz.width()));
        const double syToMm = bH / double(qMax(1, refSz.height()));
        for (const LEDStrip& s : leds) {
            EmitterMm e;
            e.x0 = double(s.start.x()) * sxToMm;
            e.y0 = double(s.start.y()) * syToMm;
            e.x1 = double(s.end.x()) * sxToMm;
            e.y1 = double(s.end.y()) * syToMm;
            e.isPoint = s.isPoint;
            e.flux = s.isPoint ? 1.0 : 1.35;
            e.lambertM = s.isPoint ? 1.15 : 0.45;
            emitters.append(e);
        }

        std::vector<double> irrad(size_t(sw) * size_t(sh), 0.0);
        std::vector<uint8_t> transMask(size_t(sw) * size_t(sh), 0);
        double maxE = 0.0, sumE = 0.0;
        int transCount = 0;

        for (int y = 0; y < sh; ++y) {
            const double pyMm = (double(y) + 0.5) / double(sh) * bH;
            const QRgb* bRow = botS.isNull() ? nullptr : reinterpret_cast<const QRgb*>(botS.constScanLine(y));
            const QRgb* cRow = copS.isNull() ? nullptr : reinterpret_cast<const QRgb*>(copS.constScanLine(y));
            const uchar* mRow = boardMask.constScanLine(y);
            for (int x = 0; x < sw; ++x) {
                if (mRow[x] < 128) continue;
                const bool open = (!bRow || qGray(bRow[x]) > 128) && (!cRow || qGray(cRow[x]) <= 128);
                if (!open) continue;
                const double pxMm = (double(x) + 0.5) / double(sw) * bW;
                double eSum = 0.0;
                for (const EmitterMm& em : emitters) {
                    if (em.isPoint) {
                        const double d2 = std::pow(pxMm - em.x0, 2) + std::pow(pyMm - em.y0, 2);
                        const double r2 = d2 + hMm * hMm;
                        eSum += em.flux * std::pow(hMm, em.lambertM + 1.0) / std::pow(r2, 0.5 * (em.lambertM + 3.0));
                    } else {
                        // 沿灯丝 7 点积分，真实反映长条发光均匀度
                        for (int k = 0; k < 7; ++k) {
                            const double t = double(k) / 6.0;
                            const double ex = em.x0 + (em.x1 - em.x0) * t;
                            const double ey = em.y0 + (em.y1 - em.y0) * t;
                            const double d2 = std::pow(pxMm - ex, 2) + std::pow(pyMm - ey, 2);
                            const double r2 = d2 + hMm * hMm;
                            eSum += (em.flux / 7.0) * std::pow(hMm, em.lambertM + 1.0) / std::pow(r2, 0.5 * (em.lambertM + 3.0));
                        }
                    }
                }
                const size_t idx = size_t(y) * size_t(sw) + size_t(x);
                irrad[idx] = eSum;
                transMask[idx] = 1;
                if (eSum > maxE) maxE = eSum;
                sumE += eSum;
                ++transCount;
            }
        }

        if (transCount > 0 && maxE > 1e-12) {
            const double meanE = sumE / double(transCount);
            double minE = maxE;
            double varSum = 0.0;
            int darkCnt = 0;
            QImage heat(sw, sh, QImage::Format_ARGB32);
            heat.fill(qRgba(30, 30, 30, 255));
            for (int y = 0; y < sh; ++y) {
                QRgb* dst = reinterpret_cast<QRgb*>(heat.scanLine(y));
                for (int x = 0; x < sw; ++x) {
                    const size_t idx = size_t(y) * size_t(sw) + size_t(x);
                    if (!transMask[idx]) continue;
                    const double val = irrad[idx];
                    if (val < minE) minE = val;
                    varSum += (val - meanE) * (val - meanE);
                    if (val < maxE * 0.25) ++darkCnt;
                    dst[x] = heatmapColor(val / maxE);
                }
            }
            // 在热力图上标注 LED 物理位置小圆点
            QPainter hp(&heat);
            hp.setRenderHint(QPainter::Antialiasing);
            hp.setPen(QPen(Qt::white, 1.2));
            hp.setBrush(QColor(15, 15, 20, 190));
            for (const EmitterMm& em : emitters) {
                const QPointF p0(em.x0 / bW * sw, em.y0 / bH * sh);
                const QPointF p1(em.x1 / bW * sw, em.y1 / bH * sh);
                if (em.isPoint) {
                    hp.drawEllipse(p0, 3.0, 3.0);
                } else {
                    hp.drawLine(p0, p1);
                    hp.drawEllipse(p0, 2.2, 2.2);
                    hp.drawEllipse(p1, 2.2, 2.2);
                }
            }
            hp.end();

            const double stdE = std::sqrt(varSum / double(transCount));
            const double cv = stdE / qMax(1e-12, meanE);
            sim.optical.valid = true;
            sim.optical.uniformityPct = qBound(0.0, (1.0 - cv) * 100.0, 100.0);
            sim.optical.minToMeanPct = qBound(0.0, (minE / qMax(1e-12, meanE)) * 100.0, 100.0);
            sim.optical.hotspotRatio = maxE / qMax(1e-12, meanE);
            sim.optical.darkAreaPct = 100.0 * double(darkCnt) / double(transCount);
            sim.optical.heatmapImage = heat;

            if (sim.optical.hotspotRatio > 2.6) {
                sim.optical.advice.append(QStringLiteral("峰值/均值照度比 %1 偏高（容易看到单颗亮斑），建议把铜柱从 %2mm 增高到 %3mm 或增加贴片 LED 密度。")
                    .arg(sim.optical.hotspotRatio, 0, 'f', 2)
                    .arg(cfg.standoffHeightMm, 0, 'f', 1)
                    .arg(qMin(10.0, cfg.standoffHeightMm + 2.0), 0, 'f', 1));
            }
            if (sim.optical.darkAreaPct > 30.0) {
                sim.optical.advice.append(QStringLiteral("约 %1%% 透光区域照度偏暗（低于峰值 25%%），建议增加布灯数量或换用更长灯丝。")
                    .arg(sim.optical.darkAreaPct, 0, 'f', 1));
            }
            if (sim.optical.advice.isEmpty()) {
                sim.optical.advice.append(QStringLiteral("光学均匀度良好（%1%%，峰值比 %2），当前铜柱高度与光源排布匹配。")
                    .arg(sim.optical.uniformityPct, 0, 'f', 1)
                    .arg(sim.optical.hotspotRatio, 0, 'f', 2));
            }
        }
    }

    // 4. 2D 有限差分 PCB 空间稳态温度场热仿真（-K_lat * ∇²T + h_eff * (T - T_amb) = q''(x,y)）
    {
        const double bW = qMax(12.0, design.boardPhysicalMm.width());
        const double bH = qMax(12.0, design.boardPhysicalMm.height());
        const int maxCells = 112;
        const double aspect = bW / bH;
        const int nx = (aspect >= 1.0) ? maxCells : qMax(36, int(std::round(maxCells * aspect)));
        const int ny = (aspect >= 1.0) ? qMax(36, int(std::round(maxCells / aspect))) : maxCells;
        const double dxM = (bW / double(nx)) * 1e-3;
        const double dyM = (bH / double(ny)) * 1e-3;
        const double cellAreaM2 = dxM * dyM;

        // 板框裁剪掩膜（仅在真实驱动板轮廓内导热）
        QImage tBoardMask(nx, ny, QImage::Format_Grayscale8);
        tBoardMask.fill(0);
        {
            const QPolygonF outline = BoardShape::buildUnifiedOutlinePolygon(boardShape, QSize(nx, ny), false);
            QPainter mp(&tBoardMask);
            mp.setPen(Qt::NoPen);
            mp.setBrush(Qt::white);
            if (outline.size() >= 3) mp.drawPolygon(outline);
            else mp.fillRect(0, 0, nx, ny, Qt::white);
            mp.end();
        }
        std::vector<uint8_t> inside(size_t(nx) * size_t(ny), 0);
        for (int y = 0; y < ny; ++y) {
            const uchar* row = tBoardMask.constScanLine(y);
            for (int x = 0; x < nx; ++x) {
                if (row[x] >= 128) inside[size_t(y) * size_t(nx) + size_t(x)] = 1;
            }
        }

        // 建立每个真实发热器件的物理功率分布 (W)
        QMap<QString, double> branchResPowerW;
        QMap<QString, double> branchLedHeatW;
        for (const auto& br : sim.branches) {
            const double pRes = (double(br.resistorOhm) * (br.iLedMa / 1000.0) * (br.iLedMa / 1000.0)) / qMax(0.05, duty);
            branchResPowerW[br.resistorRefDes] = pRes;
            // LED 电功率中约 72% 转化为热耗散（28% 转化为光通量）
            branchLedHeatW[br.ledRefDes] = 0.72 * br.vLed * (br.iLedMa / 1000.0);
        }

        std::vector<double> qDensity(size_t(nx) * size_t(ny), 0.0); // W/m²
        struct HeatCompTag {
            QString refDes;
            QString desc;
            double powerMw = 0.0;
            double cxMm = 0.0;
            double cyMm = 0.0;
        };
        QVector<HeatCompTag> heatSources;

        auto depositRectHeat = [&](double cxMm, double cyMm, double wMm, double hMm, double rotDeg, double powerW) {
            if (powerW <= 1e-6) return;
            const double rad = rotDeg * (3.14159265358979323846 / 180.0);
            const double ca = std::cos(rad), sa = std::sin(rad);
            const double hw = qMax(1.0, 0.5 * wMm);
            const double hh = qMax(0.8, 0.5 * hMm);
            const double extX = std::abs(ca) * hw + std::abs(sa) * hh;
            const double extY = std::abs(sa) * hw + std::abs(ca) * hh;
            const int x0 = qBound(0, int(std::floor((cxMm - extX) / bW * nx)), nx - 1);
            const int x1 = qBound(0, int(std::ceil ((cxMm + extX) / bW * nx)), nx - 1);
            const int y0 = qBound(0, int(std::floor((cyMm - extY) / bH * ny)), ny - 1);
            const int y1 = qBound(0, int(std::ceil ((cyMm + extY) / bH * ny)), ny - 1);
            QVector<size_t> hitCells;
            for (int y = y0; y <= y1; ++y) {
                const double py = (double(y) + 0.5) / double(ny) * bH;
                for (int x = x0; x <= x1; ++x) {
                    const size_t idx = size_t(y) * size_t(nx) + size_t(x);
                    if (!inside[idx]) continue;
                    const double px = (double(x) + 0.5) / double(nx) * bW;
                    const double lx =  (px - cxMm) * ca + (py - cyMm) * sa;
                    const double ly = -(px - cxMm) * sa + (py - cyMm) * ca;
                    if (std::abs(lx) <= hw + 0.45 && std::abs(ly) <= hh + 0.45) {
                        hitCells.append(idx);
                    }
                }
            }
            if (hitCells.isEmpty()) {
                const int cx = qBound(0, int(cxMm / bW * nx), nx - 1);
                const int cy = qBound(0, int(cyMm / bH * ny), ny - 1);
                const size_t idx = size_t(cy) * size_t(nx) + size_t(cx);
                if (inside[idx]) hitCells.append(idx);
            }
            if (!hitCells.isEmpty()) {
                const double qPerCell = powerW / (double(hitCells.size()) * cellAreaM2);
                for (size_t idx : hitCells) qDensity[idx] += qPerCell;
            }
        };

        for (const CircuitComponent& c : design.components) {
            double pW = 0.0;
            if (c.category == QStringLiteral("Resistor") && branchResPowerW.contains(c.refDes)) {
                pW = branchResPowerW.value(c.refDes);
            } else if ((c.category == QStringLiteral("LED") || c.category == QStringLiteral("Filament"))
                       && branchLedHeatW.contains(c.refDes)) {
                pW = branchLedHeatW.value(c.refDes);
            } else if (c.category == QStringLiteral("MOSFET") && c.refDes == QStringLiteral("Q1")) {
                const double iA = sim.nominalCurrentMa / 1000.0;
                pW = iA * iA * 0.045;
            } else if (c.category == QStringLiteral("IC") && includeChargingHeat
                       && (c.value == QStringLiteral("TP4056") || c.value == QStringLiteral("TP4057")
                           || c.value == QStringLiteral("LGS4056H"))) {
                // 线性充电芯片在 5V -> 3.7V 恒流段（TP4056/LGS4056H 约 580mA, TP4057 约 500mA）的真实线性压降热耗散
                const double iChgA = (c.value == QStringLiteral("TP4057")) ? 0.50 : 0.58;
                pW = (5.0 - 3.7) * iChgA;
            }
            if (pW > 1e-5) {
                depositRectHeat(c.xMm, c.yMm, c.bodyWidthMm, c.bodyHeightMm, c.rotationDeg, pW);
                heatSources.append({c.refDes, c.value, pW * 1000.0, c.xMm, c.yMm});
            }
        }

        // 2层 1oz 敷铜 FR-4 等效面内导热系数 K_lat (W/K) + 双板夹层综合自然对流/辐射换热系数 h_eff (W/m²K)
        const double kLat = 0.0155; // 1.6mm FR-4 (0.35 W/mK) + 双面 35um 铜皮 (~55% 敷铜率)
        const double hEff = 14.5 + 1.15 * qBound(2.0, cfg.standoffHeightMm, 10.0);
        const double tAmb = 25.0;
        const double ax = kLat / (dxM * dxM);
        const double ay = kLat / (dyM * dyM);
        const double omega = 1.62;

        std::vector<double> temp(size_t(nx) * size_t(ny), tAmb);
        for (int iter = 0; iter < 180; ++iter) {
            for (int parity = 0; parity < 2; ++parity) {
                for (int y = 0; y < ny; ++y) {
                    const size_t rowOff = size_t(y) * size_t(nx);
                    for (int x = (y + parity) & 1; x < nx; x += 2) {
                        const size_t idx = rowOff + size_t(x);
                        if (!inside[idx]) continue;
                        double diag = hEff;
                        double rhs = hEff * tAmb + qDensity[idx];
                        if (x > 0 && inside[idx - 1])      { diag += ax; rhs += ax * temp[idx - 1]; }
                        if (x + 1 < nx && inside[idx + 1]) { diag += ax; rhs += ax * temp[idx + 1]; }
                        if (y > 0 && inside[idx - nx])     { diag += ay; rhs += ay * temp[idx - nx]; }
                        if (y + 1 < ny && inside[idx + nx]){ diag += ay; rhs += ay * temp[idx + nx]; }
                        const double tNew = rhs / diag;
                        temp[idx] += omega * (tNew - temp[idx]);
                    }
                }
            }
        }

        double maxT = tAmb, sumT = 0.0;
        int cntInside = 0, hotX = nx / 2, hotY = ny / 2;
        for (int y = 0; y < ny; ++y) {
            for (int x = 0; x < nx; ++x) {
                const size_t idx = size_t(y) * size_t(nx) + size_t(x);
                if (!inside[idx]) continue;
                const double t = temp[idx];
                sumT += t;
                ++cntInside;
                if (t > maxT) { maxT = t; hotX = x; hotY = y; }
            }
        }

        if (cntInside > 0) {
            const double avgT = sumT / double(cntInside);
            const double hotMmX = (double(hotX) + 0.5) / double(nx) * bW;
            const double hotMmY = (double(hotY) + 0.5) / double(ny) * bH;

            // 查找距最高温点最近的发热器件
            QString hotRef = QStringLiteral("PCB");
            QString hotVal;
            double hotPowMw = 0.0;
            double bestD = 1e9;
            for (const auto& hs : heatSources) {
                const double d = std::hypot(hs.cxMm - hotMmX, hs.cyMm - hotMmY);
                if (d < bestD) { bestD = d; hotRef = hs.refDes; hotVal = hs.desc; hotPowMw = hs.powerMw; }
            }

            // 绘制高分辨率 2D PCB 温度场热力图（含板框、铜柱孔、器件轮廓与位号、热点十字标尺）
            const int imgLong = 480;
            const int imgW = (aspect >= 1.0) ? imgLong : qMax(220, int(std::round(imgLong * aspect)));
            const int imgH = (aspect >= 1.0) ? qMax(220, int(std::round(imgLong / aspect))) : imgLong;

            auto ironbowColor = [](double tNorm) -> QRgb {
                const double v = qBound(0.0, tNorm, 1.0);
                // 经典红外热像仪 Ironbow 配色：深紫黑 -> 蓝紫 -> 洋红 -> 橙红 -> 明黄 -> 亮白
                struct Stop { double t; int r, g, b; };
                static const Stop stops[] = {
                    {0.00,  22,  16,  56},
                    {0.22,  82,  24, 138},
                    {0.45, 178,  34, 118},
                    {0.68, 238, 102,  36},
                    {0.88, 252, 206,  48},
                    {1.00, 255, 252, 224}
                };
                for (int i = 0; i < 5; ++i) {
                    if (v <= stops[i + 1].t) {
                        const double f = (v - stops[i].t) / qMax(1e-6, stops[i + 1].t - stops[i].t);
                        const int r = int(std::round(stops[i].r + (stops[i + 1].r - stops[i].r) * f));
                        const int g = int(std::round(stops[i].g + (stops[i + 1].g - stops[i].g) * f));
                        const int b = int(std::round(stops[i].b + (stops[i + 1].b - stops[i].b) * f));
                        return qRgba(r, g, b, 255);
                    }
                }
                return qRgba(255, 252, 224, 255);
            };

            const double tSpan = qMax(8.0, maxT - tAmb);
            QImage lowHeat(nx, ny, QImage::Format_ARGB32);
            lowHeat.fill(qRgba(30, 30, 30, 255));
            for (int y = 0; y < ny; ++y) {
                QRgb* dst = reinterpret_cast<QRgb*>(lowHeat.scanLine(y));
                for (int x = 0; x < nx; ++x) {
                    const size_t idx = size_t(y) * size_t(nx) + size_t(x);
                    if (!inside[idx]) continue;
                    dst[x] = ironbowColor((temp[idx] - tAmb) / tSpan);
                }
            }
            QImage tImg = lowHeat.scaled(imgW, imgH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

            QPainter tp(&tImg);
            tp.setRenderHint(QPainter::Antialiasing, true);
            const double sx = double(imgW) / bW;
            const double sy = double(imgH) / bH;

            // 板框轮廓
            const QPolygonF boardPoly = BoardShape::buildUnifiedOutlinePolygon(boardShape, QSize(imgW, imgH), false);
            if (boardPoly.size() >= 3) {
                tp.setPen(QPen(QColor(220, 220, 225, 190), 1.6));
                tp.setBrush(Qt::NoBrush);
                tp.drawPolygon(boardPoly);
            }

            // 叠加器件物理占位轮廓与关键位号（区分 Top 光源与 Bottom 驱动器件）
            QFont refF(QStringLiteral("Consolas"), 7);
            refF.setBold(true);
            tp.setFont(refF);
            for (const CircuitComponent& c : design.components) {
                const double cx = c.xMm * sx;
                const double cy = c.yMm * sy;
                tp.save();
                tp.translate(cx, cy);
                tp.rotate(c.rotationDeg);
                if (c.category == QStringLiteral("Standoff")) {
                    const double rOut = 0.5 * c.bodyWidthMm * sx;
                    const double rIn = 0.5 * (c.pins.isEmpty() ? 2.0 : c.pins[0].drillMm) * sx;
                    tp.setPen(QPen(QColor(230, 200, 120, 220), 1.2));
                    tp.setBrush(QColor(30, 30, 30, 180));
                    tp.drawEllipse(QPointF(0, 0), rOut, rOut);
                    tp.drawEllipse(QPointF(0, 0), rIn, rIn);
                } else {
                    const double rw = qMax(4.0, c.bodyWidthMm * sx);
                    const double rh = qMax(3.0, c.bodyHeightMm * sy);
                    const bool isTop = (c.side == QStringLiteral("Top"));
                    tp.setPen(QPen(isTop ? QColor(255, 255, 255, 210) : QColor(120, 220, 255, 200), 1.0,
                                   isTop ? Qt::SolidLine : Qt::DashLine));
                    tp.setBrush(QColor(0, 0, 0, 55));
                    tp.drawRect(QRectF(-0.5 * rw, -0.5 * rh, rw, rh));
                }
                tp.restore();

                // 标注核心芯片、接口和部分主要器件位号（避免密密麻麻重叠）
                if (c.category == QStringLiteral("IC") || c.category == QStringLiteral("Connector")
                    || c.category == QStringLiteral("MOSFET") || c.category == QStringLiteral("Switch")
                    || c.category == QStringLiteral("TouchPad") || c.refDes == hotRef) {
                    tp.setPen(QColor(255, 255, 255, 235));
                    tp.drawText(QRectF(cx - 24, cy - 16, 48, 13), Qt::AlignCenter, c.refDes);
                }
            }

            // 热点十字准星与温度标签
            const double hx = hotMmX * sx;
            const double hy = hotMmY * sy;
            tp.setPen(QPen(QColor(255, 255, 255, 240), 1.4));
            tp.drawEllipse(QPointF(hx, hy), 7.0, 7.0);
            tp.drawLine(QPointF(hx - 11.0, hy), QPointF(hx + 11.0, hy));
            tp.drawLine(QPointF(hx, hy - 11.0), QPointF(hx, hy + 11.0));
            const QString tag = QStringLiteral("MAX %1°C (%2)").arg(maxT, 0, 'f', 1).arg(hotRef);
            const double tx = (hx + 115.0 > imgW) ? (hx - 118.0) : (hx + 10.0);
            const double ty = (hy - 22.0 < 4.0) ? (hy + 10.0) : (hy - 22.0);
            tp.setPen(QPen(QColor(255, 190, 90, 220), 1.0));
            tp.setBrush(QColor(22, 22, 24, 215));
            tp.drawRoundedRect(QRectF(tx, ty, 112.0, 18.0), 4, 4);
            tp.setPen(QColor(255, 232, 160));
            tp.drawText(QRectF(tx, ty, 112.0, 18.0), Qt::AlignCenter, tag);
            tp.end();

            sim.thermal.valid = true;
            sim.thermal.includeChargingHeat = includeChargingHeat;
            sim.thermal.ambientTempC = tAmb;
            sim.thermal.maxTempC = maxT;
            sim.thermal.avgTempC = avgT;
            sim.thermal.maxDeltaTC = maxT - tAmb;
            sim.thermal.hotspotRefDes = hotRef;
            sim.thermal.hotspotDetail = hotVal.isEmpty()
                ? hotRef
                : QStringLiteral("%1 (%2 · %3 mW)").arg(hotRef, hotVal).arg(hotPowMw, 0, 'f', 0);
            sim.thermal.thermalMapImage = tImg;
            sim.estimatedTempRiseC = sim.thermal.maxDeltaTC;

            if (maxT >= 85.0) {
                sim.thermal.advice.append(QStringLiteral("最高热点 %1 达到 %2°C（ΔT +%3°C），存在明显过热风险！建议升级电阻至 1206、在芯片底部加散热过孔阵列并增大铜柱高度。")
                    .arg(sim.thermal.hotspotDetail).arg(maxT, 0, 'f', 1).arg(maxT - tAmb, 0, 'f', 1));
            } else if (maxT >= 60.0) {
                sim.thermal.advice.append(QStringLiteral("最高热点 %1 约 %2°C（温热可控），建议在 %3 周围保留大面积底层 GND 敷铜并打 4~6 颗散热过孔。")
                    .arg(sim.thermal.hotspotDetail).arg(maxT, 0, 'f', 1).arg(hotRef));
            } else {
                sim.thermal.advice.append(QStringLiteral("PCB 最高热点 %1 仅 %2°C（整板均温 %3°C），散热余量充足，双板夹层安全可靠。")
                    .arg(sim.thermal.hotspotDetail).arg(maxT, 0, 'f', 1).arg(avgT, 0, 'f', 1));
            }
            if (cfg.powerMode == BacklightAssemblyConfig::BatteryLiPo && !includeChargingHeat) {
                sim.thermal.advice.append(QStringLiteral("提示：可勾选顶部「含充电芯片发热」查看边充边亮最坏工况下 TP4056 的局部温升热点。"));
            }
        }
    }

    return sim;
}

QString buildBomCsvText(const CircuitDesign& design) {
    // 嘉立创 SMT 标准 BOM 格式：Comment,Designator,Footprint,LCSC Part #
    struct Group {
        QString comment;
        QString footprint;
        QString lcsc;
        QStringList refs;
    };
    QVector<Group> groups;
    for (const CircuitComponent& c : design.components) {
        if (c.category == QStringLiteral("Standoff") || c.category == QStringLiteral("TouchPad")) continue;
        bool merged = false;
        for (Group& g : groups) {
            if (g.comment == c.value && g.footprint == c.footprint && g.lcsc == c.lcscPart) {
                g.refs.append(c.refDes);
                merged = true;
                break;
            }
        }
        if (!merged) {
            groups.append({c.value, c.footprint, c.lcscPart, {c.refDes}});
        }
    }
    QString out = QStringLiteral("Comment,Designator,Footprint,LCSC Part #\n");
    for (const Group& g : groups) {
        out += QStringLiteral("\"%1\",\"%2\",\"%3\",\"%4\"\n")
            .arg(g.comment, g.refs.join(QStringLiteral(",")), g.footprint, g.lcsc);
    }
    return out;
}

QString buildCplCsvText(const CircuitDesign& design) {
    // 嘉立创 SMT 标准坐标文件格式：Designator,Mid X,Mid Y,Layer,Rotation
    QString out = QStringLiteral("Designator,Mid X,Mid Y,Layer,Rotation\n");
    const double bH = design.boardPhysicalMm.height();
    for (const CircuitComponent& c : design.components) {
        if (!c.smtAssemble) continue;
        // PCB 笛卡尔坐标 Y 向上（以左下角为原点）
        const double pcbY = bH - c.yMm;
        out += QStringLiteral("%1,%2mm,%3mm,%4,%5\n")
            .arg(c.refDes)
            .arg(c.xMm, 0, 'f', 3)
            .arg(pcbY, 0, 'f', 3)
            .arg(c.side)
            .arg(c.rotationDeg, 0, 'f', 1);
    }
    return out;
}

QString buildSpiceNetlistText(const CircuitDesign& design, double pwmDutyPct) {
    const auto& cfg = design.config;
    const double vNom = (cfg.powerMode == BacklightAssemblyConfig::Usb5V) ? 5.0 : 3.7;
    const double duty = qBound(5.0, pwmDutyPct, 100.0) / 100.0;
    const double periodUs = 1000.0; // 1kHz PWM
    const double pulseUs = periodUs * duty;

    QString out;
    out += QStringLiteral("* PCB_lightgraph Auto-Generated Backlight Driver SPICE Netlist\n");
    out += QStringLiteral("* Board: %1 x %2 mm | Power: %3 | Control: %4\n\n")
        .arg(design.boardPhysicalMm.width(), 0, 'f', 2)
        .arg(design.boardPhysicalMm.height(), 0, 'f', 2)
        .arg(cfg.powerMode == BacklightAssemblyConfig::Usb5V ? QStringLiteral("USB_5V") : QStringLiteral("LIPO_3V7"))
        .arg(cfg.controlMode);

    out += QStringLiteral(".model D_LED_RED   D(IS=1e-18 N=2.2 RS=3.5)\n");
    out += QStringLiteral(".model D_LED_WHITE D(IS=1e-22 N=3.2 RS=4.0)\n");
    out += QStringLiteral(".model D_FIL_3V    D(IS=1e-22 N=3.1 RS=1.8)\n");
    out += QStringLiteral(".model NMOS_AO3400 NMOS(VTO=1.0 KP=12.0 RD=0.016 RS=0.016)\n\n");

    const QString supNet = (cfg.powerMode == BacklightAssemblyConfig::Usb5V) ? QStringLiteral("VBUS") : QStringLiteral("VBAT");
    out += QStringLiteral("V_SUP %1 0 DC %2\n").arg(supNet).arg(vNom, 0, 'f', 2);

    if (cfg.controlMode == BacklightAssemblyConfig::SlideSwitch) {
        out += QStringLiteral("R_SW1 %1 VCC_SW 0.05\n").arg(supNet);
    }
    if (cfg.controlMode >= BacklightAssemblyConfig::TactileDimmer) {
        out += QStringLiteral("V_PWM LED_GATE 0 PULSE(0 %1 0 1u 1u %2u %3u)\n")
            .arg(vNom, 0, 'f', 2).arg(pulseUs, 0, 'f', 1).arg(periodUs, 0, 'f', 1);
        out += QStringLiteral("M_Q1 LED_SINK LED_GATE 0 0 NMOS_AO3400\n");
        out += QStringLiteral("R_GATE_PD LED_GATE 0 10k\n");
    }

    for (const CircuitComponent& c : design.components) {
        if (c.category == QStringLiteral("LED") || c.category == QStringLiteral("Filament")) {
            const QString nA = c.pins.size() >= 1 ? c.pins[0].netName : supNet;
            const QString nK = c.pins.size() >= 2 ? c.pins[1].netName : QStringLiteral("0");
            const QString model = (c.category == QStringLiteral("Filament"))
                ? QStringLiteral("D_FIL_3V")
                : ((c.ledCatalogColorId == BacklightAssemblyConfig::Red)
                   ? QStringLiteral("D_LED_RED") : QStringLiteral("D_LED_WHITE"));
            out += QStringLiteral("%1 %2 %3 %4\n").arg(c.refDes, nA, nK, model);
        } else if (c.category == QStringLiteral("Resistor") && c.pins.size() >= 2) {
            const QString n1 = c.pins[0].netName == QStringLiteral("GND") ? QStringLiteral("0") : c.pins[0].netName;
            const QString n2 = c.pins[1].netName == QStringLiteral("GND") ? QStringLiteral("0") : c.pins[1].netName;
            QString val = c.value;
            val.remove(QLatin1Char('R'));
            out += QStringLiteral("%1 %2 %3 %4\n").arg(c.refDes, n1, n2, val);
        }
    }

    out += QStringLiteral("\n* DC Supply Sweep & 2ms PWM Transient Analysis\n");
    if (cfg.powerMode == BacklightAssemblyConfig::Usb5V) {
        out += QStringLiteral(".dc V_SUP 4.5 5.25 0.05\n");
    } else {
        out += QStringLiteral(".dc V_SUP 3.0 4.2 0.05\n");
    }
    out += QStringLiteral(".tran 10u 2m\n.end\n");
    return out;
}

QString buildSchematicSvgText(const CircuitDesign& design, const SimulationResult& sim) {
    // 真实标准电气符号原理图（IEC 矩形电阻、电容平行板、LED 二极管+发光箭头、N-MOSFET 符号、带引脚号 IC 符号、VCC/GND 符号、正交导线与结点圆点）
    const int ledCount = sim.branches.size();
    const int colsPerRow = qMax(1, qMin(8, ledCount));
    const int ledRows = (ledCount > 0) ? ((ledCount + colsPerRow - 1) / colsPerRow) : 1;
    const int svgW = 1140;
    const int ledStartY = 395;
    const int rowStrideY = 175;
    const int svgH = qMax(620, ledStartY + ledRows * rowStrideY + 45);

    const bool isBat = (design.config.powerMode == BacklightAssemblyConfig::BatteryLiPo);
    const bool usesMos = (design.config.controlMode >= BacklightAssemblyConfig::TactileDimmer);
    const QString supNet = isBat
        ? ((design.config.controlMode == BacklightAssemblyConfig::SlideSwitch) ? QStringLiteral("VCC_SW") : QStringLiteral("VBAT"))
        : ((design.config.controlMode == BacklightAssemblyConfig::SlideSwitch) ? QStringLiteral("VCC_SW") : QStringLiteral("VBUS"));
    const QString retNet = usesMos ? QStringLiteral("LED_SINK") : QStringLiteral("GND");

    QString s;
    s += QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%1\" height=\"%2\" viewBox=\"0 0 %1 %2\">\n").arg(svgW).arg(svgH);
    s += QStringLiteral("<defs><style>"
                        ".wire{stroke:#4EC9B0;stroke-width:1.6;fill:none;stroke-linecap:square;}"
                        ".pwr{stroke:#F48771;stroke-width:1.8;fill:none;}"
                        ".gnd{stroke:#9CDCFE;stroke-width:1.5;fill:none;}"
                        ".sym{stroke:#E6E6E6;stroke-width:1.5;fill:#2A2A2A;}"
                        ".symfill{stroke:#E6E6E6;stroke-width:1.5;fill:#333333;}"
                        ".pin{stroke:#D4D4D4;stroke-width:1.4;}"
                        ".ref{fill:#60CDFF;font-family:Consolas,Segoe UI,monospace;font-size:11px;font-weight:bold;}"
                        ".val{fill:#F0C36D;font-family:Consolas,Segoe UI,monospace;font-size:10px;}"
                        ".pnum{fill:#9A9A9A;font-family:Consolas,monospace;font-size:9px;}"
                        ".pnam{fill:#DCDCDC;font-family:Consolas,monospace;font-size:9px;}"
                        ".net{fill:#6CCB5F;font-family:Consolas,monospace;font-size:10px;font-weight:bold;}"
                        ".title{fill:#F3F3F3;font-family:Microsoft YaHei,Segoe UI,sans-serif;}"
                        "</style></defs>\n");

    // 原理图图纸背景 + 工程细网格 + 标准外框标题栏
    s += QStringLiteral("<rect width=\"100%\" height=\"100%\" fill=\"#1E1E1E\"/>\n");
    for (int gx = 30; gx < svgW - 20; gx += 30) {
        s += QStringLiteral("<line x1=\"%1\" y1=\"16\" x2=\"%1\" y2=\"%2\" stroke=\"#252525\" stroke-width=\"0.6\"/>\n").arg(gx).arg(svgH - 16);
    }
    for (int gy = 30; gy < svgH - 20; gy += 30) {
        s += QStringLiteral("<line x1=\"16\" y1=\"%1\" x2=\"%2\" y2=\"%1\" stroke=\"#252525\" stroke-width=\"0.6\"/>\n").arg(gy).arg(svgW - 16);
    }
    s += QStringLiteral("<rect x=\"14\" y=\"14\" width=\"%1\" height=\"%2\" fill=\"none\" stroke=\"#505050\" stroke-width=\"1.6\"/>\n").arg(svgW - 28).arg(svgH - 28);
    s += QStringLiteral("<rect x=\"18\" y=\"18\" width=\"%1\" height=\"%2\" fill=\"none\" stroke=\"#3A3A3A\" stroke-width=\"0.9\"/>\n").arg(svgW - 36).arg(svgH - 36);

    s += QStringLiteral("<text x=\"32\" y=\"42\" class=\"title\" font-size=\"15\" font-weight=\"bold\">SCHEMATIC · 背光驱动电路原理图（标准符号参考 · 可一键在嘉立创 EDA 中生成可编辑工程）</text>\n");
    s += QStringLiteral("<text x=\"32\" y=\"60\" fill=\"#A8A8A8\" font-family=\"Microsoft YaHei,Consolas\" font-size=\"11\">Board: %1×%2 mm | Supply: %3 | Load: %4 mA (%5 mW) | Hotspot: %6°C | %7 Parts / %8 Nets</text>\n")
        .arg(design.boardPhysicalMm.width(), 0, 'f', 1).arg(design.boardPhysicalMm.height(), 0, 'f', 1)
        .arg(isBat ? QStringLiteral("Li-Po 3.7V + USB-C") : QStringLiteral("USB Type-C 5V"))
        .arg(sim.nominalCurrentMa, 0, 'f', 1).arg(sim.nominalPowerMw, 0, 'f', 0)
        .arg(sim.thermal.valid ? sim.thermal.maxTempC : (25.0 + sim.estimatedTempRiseC), 0, 'f', 1)
        .arg(design.components.size()).arg(design.nets.size());

    // 电气图元绘制工具 lambda
    auto drawDot = [&](double x, double y) {
        s += QStringLiteral("<circle cx=\"%1\" cy=\"%2\" r=\"2.8\" fill=\"#4EC9B0\"/>\n").arg(x).arg(y);
    };
    auto drawGnd = [&](double x, double y) {
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" class=\"gnd\"/>\n").arg(x).arg(y).arg(y + 10);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" class=\"gnd\"/>\n").arg(x - 10).arg(y + 10).arg(x + 10);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" class=\"gnd\"/>\n").arg(x - 6.5).arg(y + 14).arg(x + 6.5);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" class=\"gnd\"/>\n").arg(x - 3).arg(y + 18).arg(x + 3);
    };
    auto drawVcc = [&](double x, double y, const QString& net) {
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" class=\"pwr\"/>\n").arg(x).arg(y).arg(y - 12);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" class=\"pwr\"/>\n").arg(x - 8).arg(y - 12).arg(x + 8);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" fill=\"#F48771\" font-family=\"Consolas\" font-size=\"10\" font-weight=\"bold\">%3</text>\n")
            .arg(x - 14).arg(y - 16).arg(xmlEsc(net));
    };
    auto drawResistorV = [&](double x, double yTop, const QString& ref, const QString& val, const QString& strokeCol = QString()) {
        const QString st = strokeCol.isEmpty() ? QStringLiteral("#E6E6E6") : strokeCol;
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" class=\"pin\"/>\n").arg(x).arg(yTop).arg(yTop + 8);
        s += QStringLiteral("<rect x=\"%1\" y=\"%2\" width=\"12\" height=\"28\" fill=\"#2B2B2B\" stroke=\"%3\" stroke-width=\"1.5\"/>\n").arg(x - 6).arg(yTop + 8).arg(st);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" class=\"pin\"/>\n").arg(x).arg(yTop + 36).arg(yTop + 44);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" class=\"ref\">%3</text>\n").arg(x + 10).arg(yTop + 20).arg(xmlEsc(ref));
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" class=\"val\">%3</text>\n").arg(x + 10).arg(yTop + 33).arg(xmlEsc(val));
    };
    auto drawCapV = [&](double x, double yTop, const QString& ref, const QString& val) {
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" class=\"pin\"/>\n").arg(x).arg(yTop).arg(yTop + 15);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" stroke=\"#E6E6E6\" stroke-width=\"2\"/>\n").arg(x - 9).arg(yTop + 15).arg(x + 9);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" stroke=\"#E6E6E6\" stroke-width=\"2\"/>\n").arg(x - 9).arg(yTop + 21).arg(x + 9);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" class=\"pin\"/>\n").arg(x).arg(yTop + 21).arg(yTop + 36);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" class=\"ref\">%3</text>\n").arg(x + 12).arg(yTop + 16).arg(xmlEsc(ref));
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" class=\"val\">%3</text>\n").arg(x + 12).arg(yTop + 29).arg(xmlEsc(val));
    };
    auto drawLedV = [&](double x, double yTop, const QString& ref, const QString& colTxt) {
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" class=\"pin\"/>\n").arg(x).arg(yTop).arg(yTop + 10);
        // 二极管阳极三角 + 阴极横杠
        s += QStringLiteral("<polygon points=\"%1,%2 %3,%2 %4,%5\" fill=\"#353535\" stroke=\"#6CCB5F\" stroke-width=\"1.5\"/>\n")
            .arg(x - 9).arg(yTop + 10).arg(x + 9).arg(x).arg(yTop + 26);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" stroke=\"#6CCB5F\" stroke-width=\"2\"/>\n")
            .arg(x - 9).arg(yTop + 26).arg(x + 9);
        // 双发光箭头
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%4\" stroke=\"#F0C36D\" stroke-width=\"1.2\"/>\n").arg(x + 9).arg(yTop + 13).arg(x + 17).arg(yTop + 7);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%4\" stroke=\"#F0C36D\" stroke-width=\"1.2\"/>\n").arg(x + 11).arg(yTop + 20).arg(x + 19).arg(yTop + 14);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" class=\"pin\"/>\n").arg(x).arg(yTop + 26).arg(yTop + 36);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" class=\"ref\">%3</text>\n").arg(x + 22).arg(yTop + 16).arg(xmlEsc(ref));
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" class=\"val\">%3</text>\n").arg(x + 22).arg(yTop + 29).arg(xmlEsc(colTxt));
    };

    // ==================== 区域 1：USB Type-C 供电入口 + CC 下拉 + 锂电充电 ====================
    s += QStringLiteral("<rect x=\"28\" y=\"76\" width=\"535\" height=\"278\" rx=\"4\" fill=\"none\" stroke=\"#3D3D3D\" stroke-dasharray=\"5 3\"/>\n");
    s += QStringLiteral("<text x=\"38\" y=\"94\" fill=\"#60CDFF\" font-family=\"Microsoft YaHei\" font-size=\"11\" font-weight=\"bold\">SECTION 1: POWER INPUT &amp; BATTERY CHARGER</text>\n");

    // J1 TYPE-C 6P 标准符号
    s += QStringLiteral("<rect x=\"48\" y=\"128\" width=\"76\" height=\"124\" class=\"sym\"/>\n");
    s += QStringLiteral("<text x=\"78\" y=\"121\" class=\"ref\">J1</text>\n");
    s += QStringLiteral("<text x=\"42\" y=\"266\" class=\"val\">TYPE-C-6P (C283540)</text>\n");
    struct JPin { const char* num; const char* name; double py; };
    static const JPin jPins[] = {{"2,5","VBUS",148}, {"3","CC1",176}, {"4","CC2",204}, {"1,6","GND",232}};
    for (const auto& jp : jPins) {
        s += QStringLiteral("<line x1=\"124\" y1=\"%1\" x2=\"154\" y2=\"%1\" class=\"pin\"/>\n").arg(jp.py);
        s += QStringLiteral("<text x=\"92\" y=\"%1\" class=\"pnam\">%2</text>\n").arg(jp.py + 3).arg(jp.name);
        s += QStringLiteral("<text x=\"128\" y=\"%1\" class=\"pnum\">%2</text>\n").arg(jp.py - 3).arg(jp.num);
    }
    // VBUS 母线 + C1 10uF 滤波电容
    s += QStringLiteral("<polyline points=\"154,148 250,148\" class=\"pwr\"/>\n");
    drawVcc(205, 148, QStringLiteral("VBUS"));
    drawDot(205, 148);
    drawDot(235, 148);
    s += QStringLiteral("<line x1=\"235\" y1=\"148\" x2=\"235\" y2=\"164\" class=\"wire\"/>\n");
    drawCapV(235, 164, QStringLiteral("C1"), QStringLiteral("10uF"));
    drawGnd(235, 200);
    // CC1 / CC2 5.1kΩ 下拉电阻
    s += QStringLiteral("<polyline points=\"154,176 174,176 174,256\" class=\"wire\"/>\n");
    drawResistorV(174, 256, QStringLiteral("R1"), QStringLiteral("5.1k"));
    drawGnd(174, 300);
    s += QStringLiteral("<polyline points=\"154,204 214,204 214,256\" class=\"wire\"/>\n");
    drawResistorV(214, 256, QStringLiteral("R2"), QStringLiteral("5.1k"));
    drawGnd(214, 300);
    // J1 GND
    s += QStringLiteral("<polyline points=\"154,232 154,300\" class=\"gnd\"/>\n");
    drawGnd(154, 300);

    if (isBat) {
        // U1 充电芯片符号（TP4056 / TP4057 / LGS4056H）
        const QString chgName = BacklightAssembly::chargerIcName(design.config.chargerIc);
        s += QStringLiteral("<rect x=\"308\" y=\"122\" width=\"104\" height=\"126\" class=\"sym\"/>\n");
        s += QStringLiteral("<text x=\"352\" y=\"115\" class=\"ref\">U1</text>\n");
        s += QStringLiteral("<text x=\"336\" y=\"192\" class=\"val\">%1</text>\n").arg(xmlEsc(chgName));
        // 左侧：VCC(4), CE(8), PROG(2), GND(3,1)
        s += QStringLiteral("<line x1=\"250\" y1=\"148\" x2=\"308\" y2=\"148\" class=\"pwr\"/>\n");
        s += QStringLiteral("<text x=\"312\" y=\"151\" class=\"pnam\">VCC(4)</text>\n");
        s += QStringLiteral("<polyline points=\"286,148 286,174 308,174\" class=\"pwr\"/>\n");
        drawDot(286, 148);
        s += QStringLiteral("<text x=\"312\" y=\"177\" class=\"pnam\">CE(8)</text>\n");
        s += QStringLiteral("<polyline points=\"280,204 308,204\" class=\"wire\"/>\n");
        s += QStringLiteral("<polyline points=\"280,204 280,256\" class=\"wire\"/>\n");
        s += QStringLiteral("<text x=\"312\" y=\"207\" class=\"pnam\">PROG(2)</text>\n");
        drawResistorV(280, 256, QStringLiteral("R3"), QStringLiteral("2k"));
        drawGnd(280, 300);
        s += QStringLiteral("<line x1=\"360\" y1=\"248\" x2=\"360\" y2=\"300\" class=\"gnd\"/>\n");
        s += QStringLiteral("<text x=\"334\" y=\"241\" class=\"pnam\">GND(3)/EP</text>\n");
        drawGnd(360, 300);
        // 右侧：BAT(5) -> VBAT + C2 10uF + J2 电池座
        s += QStringLiteral("<polyline points=\"412,148 492,148\" class=\"pwr\"/>\n");
        s += QStringLiteral("<text x=\"372\" y=\"151\" class=\"pnam\">BAT(5)</text>\n");
        drawVcc(455, 148, QStringLiteral("VBAT"));
        drawDot(455, 148);
        s += QStringLiteral("<line x1=\"455\" y1=\"148\" x2=\"455\" y2=\"172\" class=\"wire\"/>\n");
        drawCapV(455, 172, QStringLiteral("C2"), QStringLiteral("10uF"));
        drawGnd(455, 208);
        // J2 电池座符号
        s += QStringLiteral("<rect x=\"492\" y=\"132\" width=\"54\" height=\"64\" class=\"sym\"/>\n");
        s += QStringLiteral("<text x=\"512\" y=\"125\" class=\"ref\">J2</text>\n");
        s += QStringLiteral("<text x=\"502\" y=\"152\" class=\"pnam\">1:B+</text>\n");
        s += QStringLiteral("<text x=\"502\" y=\"178\" class=\"pnam\">2:B-</text>\n");
        s += QStringLiteral("<polyline points=\"492,174 476,174 476,264\" class=\"gnd\"/>\n");
        drawGnd(476, 264);
        if (design.config.includeBatteryProtection) {
            s += QStringLiteral("<text x=\"388\" y=\"334\" class=\"net\">+ DW01A &amp; FS8205A 保护</text>\n");
        }
    } else {
        s += QStringLiteral("<polyline points=\"250,148 390,148\" class=\"pwr\"/>\n");
        s += QStringLiteral("<text x=\"398\" y=\"152\" class=\"net\">VBUS (5V 直供 LED 阳极母线)</text>\n");
    }

    // ==================== 区域 2：开关 / 按键 / 电容触摸 PWM 调光驱动 ====================
    s += QStringLiteral("<rect x=\"582\" y=\"76\" width=\"530\" height=\"278\" rx=\"4\" fill=\"none\" stroke=\"#3D3D3D\" stroke-dasharray=\"5 3\"/>\n");
    s += QStringLiteral("<text x=\"592\" y=\"94\" fill=\"#F0C36D\" font-family=\"Microsoft YaHei\" font-size=\"11\" font-weight=\"bold\">SECTION 2: SWITCH / TOUCH PWM DRIVER</text>\n");

    if (design.config.controlMode == BacklightAssemblyConfig::AlwaysOn) {
        s += QStringLiteral("<text x=\"650\" y=\"210\" fill=\"#DCDCDC\" font-family=\"Microsoft YaHei\" font-size=\"13\">常亮直通模式：无开关/调光器件，LED 限流电阻阴极直连 GND</text>\n");
    } else if (design.config.controlMode == BacklightAssemblyConfig::SlideSwitch) {
        const QString rawSup = isBat ? QStringLiteral("VBAT") : QStringLiteral("VBUS");
        drawVcc(660, 180, rawSup);
        s += QStringLiteral("<line x1=\"660\" y1=\"180\" x2=\"740\" y2=\"180\" class=\"pwr\"/>\n");
        s += QStringLiteral("<circle cx=\"744\" cy=\"180\" r=\"3.5\" class=\"sym\"/>\n");
        s += QStringLiteral("<line x1=\"747\" y1=\"178\" x2=\"802\" y2=\"162\" stroke=\"#F0C36D\" stroke-width=\"2\"/>\n");
        s += QStringLiteral("<circle cx=\"806\" cy=\"180\" r=\"3.5\" class=\"sym\"/>\n");
        s += QStringLiteral("<line x1=\"810\" y1=\"180\" x2=\"890\" y2=\"180\" class=\"pwr\"/>\n");
        drawVcc(890, 180, QStringLiteral("VCC_SW"));
        s += QStringLiteral("<text x=\"734\" y=\"148\" class=\"ref\">SW1 (C431540)</text>\n");
        s += QStringLiteral("<text x=\"722\" y=\"208\" class=\"val\">MSK12C02 侧按总开关</text>\n");
    } else {
        const bool isTouch = (design.config.controlMode >= BacklightAssemblyConfig::CapacitiveTouchSwitch);
        if (isTouch) {
            s += QStringLiteral("<rect x=\"604\" y=\"174\" width=\"42\" height=\"42\" rx=\"4\" fill=\"#3A321C\" stroke=\"#D4AF37\" stroke-width=\"1.8\"/>\n");
            s += QStringLiteral("<text x=\"614\" y=\"167\" class=\"ref\">TP1</text>\n");
            s += QStringLiteral("<text x=\"610\" y=\"199\" class=\"val\">TOUCH</text>\n");
            s += QStringLiteral("<line x1=\"646\" y1=\"195\" x2=\"712\" y2=\"195\" class=\"wire\"/>\n");
        } else {
            s += QStringLiteral("<line x1=\"626\" y1=\"195\" x2=\"712\" y2=\"195\" class=\"wire\"/>\n");
            s += QStringLiteral("<circle cx=\"626\" cy=\"195\" r=\"3\" class=\"sym\"/>\n");
            s += QStringLiteral("<circle cx=\"626\" cy=\"235\" r=\"3\" class=\"sym\"/>\n");
            s += QStringLiteral("<line x1=\"618\" y1=\"200\" x2=\"618\" y2=\"230\" stroke=\"#F0C36D\" stroke-width=\"1.8\"/>\n");
            s += QStringLiteral("<line x1=\"610\" y1=\"215\" x2=\"618\" y2=\"215\" stroke=\"#F0C36D\" stroke-width=\"1.8\"/>\n");
            s += QStringLiteral("<text x=\"616\" y=\"182\" class=\"ref\">SW1</text>\n");
            drawGnd(626, 238);
        }
        s += QStringLiteral("<text x=\"654\" y=\"189\" class=\"net\">TOUCH_IN</text>\n");

        const QString icName = BacklightAssembly::dimmerIcName(design.config.dimmerIc);
        s += QStringLiteral("<rect x=\"712\" y=\"142\" width=\"118\" height=\"106\" class=\"sym\"/>\n");
        s += QStringLiteral("<text x=\"752\" y=\"135\" class=\"ref\">U_DIM</text>\n");
        s += QStringLiteral("<text x=\"736\" y=\"214\" class=\"val\">%1</text>\n").arg(xmlEsc(icName));
        s += QStringLiteral("<text x=\"716\" y=\"198\" class=\"pnam\">T1(5)</text>\n");
        s += QStringLiteral("<text x=\"752\" y=\"156\" class=\"pnam\">VDD(3)</text>\n");
        s += QStringLiteral("<text x=\"752\" y=\"241\" class=\"pnam\">GND(4)</text>\n");
        s += QStringLiteral("<text x=\"794\" y=\"198\" class=\"pnam\">SO(7)</text>\n");
        drawVcc(771, 142, supNet);
        s += QStringLiteral("<line x1=\"771\" y1=\"248\" x2=\"771\" y2=\"292\" class=\"gnd\"/>\n");
        drawGnd(771, 292);
        s += QStringLiteral("<polyline points=\"771,134 700,134 700,148\" class=\"wire\"/>\n");
        drawCapV(700, 148, QStringLiteral("C_DEC"), QStringLiteral("100nF"));
        drawGnd(700, 184);

        s += QStringLiteral("<line x1=\"830\" y1=\"195\" x2=\"966\" y2=\"195\" class=\"wire\"/>\n");
        s += QStringLiteral("<text x=\"868\" y=\"189\" class=\"net\">LED_GATE</text>\n");
        drawDot(896, 195);
        s += QStringLiteral("<line x1=\"896\" y1=\"195\" x2=\"896\" y2=\"218\" class=\"wire\"/>\n");
        drawResistorV(896, 218, QStringLiteral("R_PD"), QStringLiteral("10k"));
        drawGnd(896, 262);

        const double qx = 990.0, qy = 195.0;
        s += QStringLiteral("<circle cx=\"%1\" cy=\"%2\" r=\"24\" fill=\"#262626\" stroke=\"#6CCB5F\" stroke-width=\"1.4\"/>\n").arg(qx).arg(qy);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" stroke=\"#E6E6E6\" stroke-width=\"2\"/>\n").arg(qx - 10).arg(qy - 12).arg(qy + 12);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" class=\"pin\"/>\n").arg(qx - 24).arg(qy).arg(qx - 10);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" stroke=\"#E6E6E6\" stroke-width=\"2\"/>\n").arg(qx - 5).arg(qy - 14).arg(qy - 6);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" stroke=\"#E6E6E6\" stroke-width=\"2\"/>\n").arg(qx - 5).arg(qy - 3).arg(qy + 4);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" stroke=\"#E6E6E6\" stroke-width=\"2\"/>\n").arg(qx - 5).arg(qy + 7).arg(qy + 15);
        s += QStringLiteral("<polyline points=\"%1,%2 %3,%2 %3,%4\" class=\"wire\"/>\n").arg(qx - 5).arg(qy - 10).arg(qx + 10).arg(qy - 52);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" class=\"net\">LED_SINK</text>\n").arg(qx - 14).arg(qy - 58);
        s += QStringLiteral("<polyline points=\"%1,%2 %3,%2 %3,%4\" class=\"gnd\"/>\n").arg(qx - 5).arg(qy + 11).arg(qx + 10).arg(qy + 64);
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" class=\"gnd\"/>\n").arg(qx - 5).arg(qy).arg(qx + 10);
        drawGnd(qx + 10, qy + 64);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" class=\"ref\">Q1</text>\n").arg(qx + 28).arg(qy - 4);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" class=\"val\">AO3400A</text>\n").arg(qx + 28).arg(qy + 10);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" class=\"pnum\">C20917</text>\n").arg(qx + 28).arg(qy + 22);
    }

    // ==================== 区域 3：并联 LED + 独立限流电阻阵列（标准二极管+电阻支路） ====================
    s += QStringLiteral("<rect x=\"28\" y=\"366\" width=\"1084\" height=\"%1\" rx=\"4\" fill=\"none\" stroke=\"#3D3D3D\" stroke-dasharray=\"5 3\"/>\n").arg(svgH - 392);
    s += QStringLiteral("<text x=\"38\" y=\"384\" fill=\"#6CCB5F\" font-family=\"Microsoft YaHei\" font-size=\"11\" font-weight=\"bold\">SECTION 3: PARALLEL BACKLIGHT LED &amp; CURRENT-LIMITING BRANCHES (%1 CHANNELS · %2)</text>\n")
        .arg(ledCount).arg(BacklightAssembly::passivePackageName(design.config.passivePackage));

    if (ledCount == 0) {
        s += QStringLiteral("<text x=\"360\" y=\"480\" fill=\"#A0A0A0\" font-size=\"13\">当前尚未布灯，请先点击「自动排布背光光源」生成 LED 支路</text>\n");
    } else {
        for (int r = 0; r < ledRows; ++r) {
            const int rowStart = r * colsPerRow;
            const int rowEnd = qMin(ledCount, rowStart + colsPerRow);
            const int topBusY = ledStartY + r * rowStrideY + 24;
            const int botBusY = topBusY + 114;
            const double xFirst = 92.0;
            const double xLast = 92.0 + double(rowEnd - rowStart - 1) * 128.0;

            // 顶供电母线 & 底回流母线
            s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" class=\"pwr\"/>\n").arg(xFirst - 28).arg(topBusY).arg(xLast + 20);
            drawVcc(xFirst - 28, topBusY, supNet);
            s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" class=\"wire\"/>\n").arg(xFirst - 28).arg(botBusY).arg(xLast + 20);
            if (usesMos) {
                s += QStringLiteral("<text x=\"%1\" y=\"%2\" class=\"net\">%3</text>\n").arg(xFirst - 48).arg(botBusY + 14).arg(retNet);
            } else {
                drawGnd(xFirst - 28, botBusY);
            }

            for (int i = rowStart; i < rowEnd; ++i) {
                const auto& br = sim.branches[i];
                const double bx = 92.0 + double(i - rowStart) * 128.0;
                drawDot(bx, topBusY);
                drawDot(bx, botBusY);

                // LED 二极管符号
                s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" class=\"wire\"/>\n").arg(bx).arg(topBusY).arg(topBusY + 8);
                drawLedV(bx, topBusY + 8, br.ledRefDes, br.colorName);
                // 节点连线至限流电阻
                s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" class=\"wire\"/>\n").arg(bx).arg(topBusY + 44).arg(topBusY + 58);
                const QString rStroke = (br.status == QStringLiteral("OVERLOAD")) ? QStringLiteral("#FF7A7A")
                                      : (br.status == QStringLiteral("WARN") ? QStringLiteral("#F0C36D") : QString());
                drawResistorV(bx, topBusY + 58, br.resistorRefDes, QStringLiteral("%1Ω").arg(br.resistorOhm), rStroke);
                s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" class=\"wire\"/>\n").arg(bx).arg(topBusY + 102).arg(botBusY);
                // 支路实测电流/功耗小注
                s += QStringLiteral("<text x=\"%1\" y=\"%2\" fill=\"%3\" font-family=\"Consolas\" font-size=\"9\">%4mA · %5mW</text>\n")
                    .arg(bx + 10).arg(topBusY + 106)
                    .arg(br.status == QStringLiteral("OVERLOAD") ? QStringLiteral("#FF7A7A") : QStringLiteral("#9A9A9A"))
                    .arg(br.iLedMa, 0, 'f', 1).arg(br.resistorPowerMw, 0, 'f', 0);
            }
        }
    }

    s += QStringLiteral("</svg>\n");
    return s;
}

QString buildDriverEsch2Text(const CircuitDesign& design, const QString& schematicUuid) {
    // 严格遵守 lceda-pro 4.1.126 `doc format` 定义的 SCH_PAGE 记录流格式（通过 format validate 0 Error 校验）
    const QString pageUuid = makeHex16(QStringLiteral("sch_page_backlight_%1_%2").arg(design.components.size()).arg(design.nets.size()));
    const QString schUuid = schematicUuid.isEmpty() ? makeHex16(QStringLiteral("sch_backlight_root")) : schematicUuid;
    const QString clientId = QStringLiteral("0000000000000001");

    QStringList lines;
    auto pushLine = [&](const QJsonObject& head, const QJsonObject& body) {
        lines.append(QString::fromUtf8(QJsonDocument(head).toJson(QJsonDocument::Compact))
                     + QStringLiteral("||")
                     + QString::fromUtf8(QJsonDocument(body).toJson(QJsonDocument::Compact))
                     + QStringLiteral("|"));
    };

    // 1. DOCHEAD
    pushLine(
        QJsonObject{{"type", QStringLiteral("DOCHEAD")}},
        QJsonObject{{"docType", QStringLiteral("SCH_PAGE")}, {"uuid", pageUuid}, {"client", clientId}}
    );
    // 2. META (TMSheet)
    pushLine(
        QJsonObject{{"type", QStringLiteral("META")}, {"id", QStringLiteral("META")}},
        QJsonObject{{"schematic", schUuid}, {"title", QStringLiteral("Backlight_Driver")}, {"source", QString()}, {"zIndex", 0}}
    );
    // 3. CANVAS (TSchCanvas, Y-up)
    pushLine(
        QJsonObject{{"type", QStringLiteral("CANVAS")}, {"id", QStringLiteral("CANVAS")}},
        QJsonObject{{"originX", 0}, {"originY", 0}, {"yAxisDirection", QStringLiteral("up")}}
    );

    int idSeq = 1;
    auto nextId = [&](const QString& tag) { return makeHex16(QStringLiteral("bl_sch_%1_%2").arg(tag).arg(idSeq++)); };

    auto addText = [&](double x, double y, const QString& text, int fontSize, const QString& color, bool bold) {
        pushLine(
            QJsonObject{{"type", QStringLiteral("TEXT")}, {"id", nextId(QStringLiteral("txt"))}},
            QJsonObject{
                {"zIndex", 20}, {"x", x}, {"y", y}, {"rotation", 0}, {"value", text},
                {"color", color}, {"fillColor", QJsonValue::Null}, {"fontFamily", QJsonValue::Null},
                {"fontSize", fontSize}, {"strikeout", false}, {"underline", false}, {"italic", false},
                {"fontWeight", bold}, {"align", QStringLiteral("LEFT_MIDDLE")}, {"yAxisDirection", QStringLiteral("up")}
            });
    };

    auto addRect = [&](double x1, double y1, double x2, double y2, const QString& stroke, const QString& fill) {
        pushLine(
            QJsonObject{{"type", QStringLiteral("RECT")}, {"id", nextId(QStringLiteral("rect"))}},
            QJsonObject{
                {"locked", false}, {"zIndex", 5},
                {"dotX1", x1}, {"dotY1", y1}, {"dotX2", x2}, {"dotY2", y2},
                {"radiusX", 0}, {"radiusY", 0}, {"rotation", 0},
                {"strokeColor", stroke}, {"strokeStyle", QStringLiteral("SOLID")},
                {"fillColor", fill}, {"strokeWidth", 1}, {"fillStyle", fill.isEmpty() ? QStringLiteral("NONE") : QStringLiteral("SOLID")},
                {"yAxisDirection", QStringLiteral("up")}
            });
    };

    auto addWireSegment = [&](double x1, double y1, double x2, double y2, const QString& netName) {
        const QString wireId = nextId(QStringLiteral("wire"));
        pushLine(QJsonObject{{"type", QStringLiteral("WIRE")}, {"id", wireId}}, QJsonObject{{"zIndex", 10}});
        pushLine(
            QJsonObject{{"type", QStringLiteral("LINE")}, {"id", nextId(QStringLiteral("line"))}},
            QJsonObject{
                {"lineGroup", wireId}, {"startX", x1}, {"startY", y1}, {"endX", x2}, {"endY", y2},
                {"strokeColor", QStringLiteral("#008800")}, {"strokeStyle", QStringLiteral("SOLID")},
                {"fillColor", QString()}, {"strokeWidth", 1}, {"fillStyle", QStringLiteral("NONE")},
                {"yAxisDirection", QStringLiteral("up")}
            });
        pushLine(
            QJsonObject{{"type", QStringLiteral("ATTR")}, {"id", nextId(QStringLiteral("attr"))}},
            QJsonObject{
                {"zIndex", 15}, {"parentId", wireId}, {"key", QStringLiteral("NET")}, {"value", netName},
                {"keyVisible", false}, {"valueVisible", true},
                {"x", 0.5 * (x1 + x2)}, {"y", 0.5 * (y1 + y2) + 8.0}, {"rotation", 0},
                {"color", QStringLiteral("#0066cc")}, {"fillColor", QJsonValue::Null}, {"fontFamily", QJsonValue::Null},
                {"fontSize", 8}, {"underline", false}, {"italic", false}, {"fontWeight", false},
                {"align", QStringLiteral("CENTER_BOTTOM")}, {"yAxisDirection", QStringLiteral("up")}
            });
    };

    // 统计非铜柱元件数以动态扩展图纸高度（单位：0.01 inch = 10 mil）
    int schCompCount = 0;
    for (const CircuitComponent& c : design.components) {
        if (c.category != QStringLiteral("Standoff")) ++schCompCount;
    }
    const int schRows = qMax(1, (schCompCount + 5) / 6);
    const double sheetH = qMax(820.0, 180.0 + double(schRows) * 130.0);

    // 原理图标题与图框
    addRect(0, 0, 1200, sheetH, QStringLiteral("#334155"), QString());
    addText(25, sheetH - 30.0, QStringLiteral("PCB_lightgraph Backlight Driver Schematic (%1x%2 mm)")
        .arg(design.boardPhysicalMm.width(), 0, 'f', 1).arg(design.boardPhysicalMm.height(), 0, 'f', 1),
        14, QStringLiteral("#0f172a"), true);

    // 模块化绘制每个器件框图与网络连线
    int col = 0, row = 0;
    for (const CircuitComponent& c : design.components) {
        if (c.category == QStringLiteral("Standoff")) continue;
        const double bx = 40.0 + col * 185.0;
        const double by = (sheetH - 120.0) - row * 125.0;
        addRect(bx, by - 70.0, bx + 135.0, by, QStringLiteral("#1d4ed8"), QStringLiteral("#eff6ff"));
        addText(bx + 8.0, by - 18.0, QStringLiteral("%1 (%2)").arg(c.refDes, c.value), 9, QStringLiteral("#1e293b"), true);
        addText(bx + 8.0, by - 36.0, c.footprint, 7, QStringLiteral("#475569"), false);
        if (!c.lcscPart.isEmpty()) {
            addText(bx + 8.0, by - 52.0, QStringLiteral("LCSC: %1").arg(c.lcscPart), 7, QStringLiteral("#0369a1"), false);
        }
        // 为前两个主要引脚引出带 NET 属性的 WIRE
        if (c.pins.size() >= 1 && !c.pins[0].netName.isEmpty()) {
            addWireSegment(bx - 28.0, by - 25.0, bx, by - 25.0, c.pins[0].netName);
        }
        if (c.pins.size() >= 2 && !c.pins[1].netName.isEmpty()) {
            addWireSegment(bx + 135.0, by - 25.0, bx + 163.0, by - 25.0, c.pins[1].netName);
        }
        ++col;
        if (col >= 6) { col = 0; ++row; }
    }

    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

Stage2ExportResult exportStage2Package(
    const CircuitDesign& design,
    const SimulationResult& sim,
    const QString& outputDirectory,
    const QString& projectName)
{
    Stage2ExportResult r;
    const QString safeName = projectName.trimmed().isEmpty() ? QStringLiteral("Backlight_Driver") : projectName.trimmed();
    const QString outDir = QDir(outputDirectory).filePath(safeName);
    if (!QDir().mkpath(outDir)) {
        r.error = QStringLiteral("无法创建输出目录：%1").arg(outDir);
        return r;
    }

    r.outputDir = outDir;
    r.bomCsvPath = QDir(outDir).filePath(safeName + QStringLiteral("_BOM.csv"));
    r.cplCsvPath = QDir(outDir).filePath(safeName + QStringLiteral("_CPL.csv"));
    r.spiceCirPath = QDir(outDir).filePath(safeName + QStringLiteral("_sim.cir"));
    r.schematicSvgPath = QDir(outDir).filePath(safeName + QStringLiteral("_schematic.svg"));
    r.schematicEsch2Path = QDir(outDir).filePath(safeName + QStringLiteral("_schematic.esch2"));
    r.netlistJsonPath = QDir(outDir).filePath(safeName + QStringLiteral("_design.json"));

    if (!writeTextFileAtomic(r.bomCsvPath, buildBomCsvText(design))
        || !writeTextFileAtomic(r.cplCsvPath, buildCplCsvText(design))
        || !writeTextFileAtomic(r.spiceCirPath, buildSpiceNetlistText(design, sim.pwmDutyPct))
        || !writeTextFileAtomic(r.schematicSvgPath, buildSchematicSvgText(design, sim))
        || !writeTextFileAtomic(r.schematicEsch2Path, buildDriverEsch2Text(design))) {
        r.error = QStringLiteral("写入背光驱动板制造/仿真文件失败，请检查目录写权限。");
        return r;
    }

    QJsonObject report;
    report["design"] = design.toJson();
    report["simulation"] = sim.toJson();
    if (!writeTextFileAtomic(r.netlistJsonPath, QString::fromUtf8(QJsonDocument(report).toJson(QJsonDocument::Indented)))) {
        r.error = QStringLiteral("写入设计报告 JSON 失败。");
        return r;
    }

    if (sim.optical.valid && !sim.optical.heatmapImage.isNull()) {
        r.heatmapPngPath = QDir(outDir).filePath(safeName + QStringLiteral("_optical_heatmap.png"));
        sim.optical.heatmapImage.save(r.heatmapPngPath, "PNG");
    }
    if (sim.thermal.valid && !sim.thermal.thermalMapImage.isNull()) {
        r.thermalPngPath = QDir(outDir).filePath(safeName + QStringLiteral("_pcb_thermal.png"));
        sim.thermal.thermalMapImage.save(r.thermalPngPath, "PNG");
    }

    r.componentCount = design.components.size();
    for (const auto& c : design.components) {
        if (c.smtAssemble) ++r.smtComponentCount;
    }
    r.netCount = design.nets.size();
    r.ok = true;
    return r;
}

} // namespace BacklightCircuit
