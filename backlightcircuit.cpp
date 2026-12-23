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
    // 常用立创基础库贴片电阻编号（含 CC 5.1kΩ、上拉/下拉 10kΩ、编程 2kΩ、指示 1kΩ 及常见限流值）
    if (passivePkg == BacklightAssemblyConfig::Pkg0603) {
        switch (ohm) {
        case 10:    return QStringLiteral("C22859");
        case 20:    return QStringLiteral("C22962");
        case 22:    return QStringLiteral("C23345");
        case 33:    return QStringLiteral("C23140");
        case 47:    return QStringLiteral("C23182");
        case 68:    return QStringLiteral("C23212");
        case 100:   return QStringLiteral("C22775");
        case 110:   return QStringLiteral("C25804");
        case 120:   return QStringLiteral("C22787");
        case 150:   return QStringLiteral("C22808");
        case 1000:  return QStringLiteral("C21190");
        case 2000:  return QStringLiteral("C22975");
        case 5100:  return QStringLiteral("C23186");
        case 10000: return QStringLiteral("C25804");
        default:    return QStringLiteral("LCSC-R0603-%1R").arg(ohm);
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
        case 100:   return QStringLiteral("C17901");
        case 1000:  return QStringLiteral("C4410");
        case 2000:  return QStringLiteral("C17935");
        case 5100:  return QStringLiteral("C17994");
        case 10000: return QStringLiteral("C17902");
        default:    return QStringLiteral("LCSC-R1206-%1R").arg(ohm);
        }
    }
    // 0805 默认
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
    case 2000:  return QStringLiteral("C17530");
    case 5100:  return QStringLiteral("C27834");
    case 10000: return QStringLiteral("C17414");
    default:    return QStringLiteral("LCSC-R0805-%1R").arg(ohm);
    }
}

QString smdLedLcscCode(int smdPackage, int colorId) {
    // 常见立创商城贴片 LED 编号表（6 色 × 3 封装）
    static const char* k0603[6] = {"C72038", "C2290", "C2286", "C72041", "C5149202", "C72043"};
    static const char* k0805[6] = {"C2297",  "C34499", "C84256", "C2293", "C2843785", "C2296"};
    static const char* k2835[6] = {"C2843778", "C114587", "C2985977", "C2843780", "C2985981", "C2843782"};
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
        j1.value = QStringLiteral("TYPE-C-6P");
        j1.category = QStringLiteral("Connector");
        j1.footprint = QStringLiteral("USB-C-SMD_TYPE-C-31-M-12");
        j1.lcscPart = QStringLiteral("C2765186");
        j1.description = QStringLiteral("USB Type-C 6P 仅供电母座");
        j1.side = QStringLiteral("Bottom");
        j1.xMm = usbPt.x();
        j1.yMm = usbPt.y();
        j1.rotationDeg = usbRot;
        j1.bodyWidthMm = 9.0;
        j1.bodyHeightMm = 7.3;
        j1.pins = {
            {QStringLiteral("A1B12"), QStringLiteral("GND"),  -3.2, -2.5, 0.6, 1.8, 0.0, QStringLiteral("GND")},
            {QStringLiteral("A4B9"),  QStringLiteral("VBUS"), -1.8, -2.5, 0.6, 1.8, 0.0, QStringLiteral("VBUS")},
            {QStringLiteral("A5"),    QStringLiteral("CC1"),  -0.6, -2.5, 0.5, 1.8, 0.0, QStringLiteral("CC1")},
            {QStringLiteral("B5"),    QStringLiteral("CC2"),  +0.6, -2.5, 0.5, 1.8, 0.0, QStringLiteral("CC2")},
            {QStringLiteral("B4A9"),  QStringLiteral("VBUS"), +1.8, -2.5, 0.6, 1.8, 0.0, QStringLiteral("VBUS")},
            {QStringLiteral("B1A12"), QStringLiteral("GND"),  +3.2, -2.5, 0.6, 1.8, 0.0, QStringLiteral("GND")}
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
            uChg.lcscPart = isLgs ? QStringLiteral("C5139878") : QStringLiteral("C16581");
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
                {QStringLiteral("8"), QStringLiteral("CE"),    -1.905, +2.6, 0.6, 1.5, 0.0, QStringLiteral("VBUS")}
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
            jBat.lcscPart = QStringLiteral("C265001");
            jBat.description = QStringLiteral("MX1.25 2P 卧贴锂电池座");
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
                uDim.lcscPart = QStringLiteral("C2908660");
                uDim.description = QStringLiteral("物理按键无级 PWM 调光 IC");
                uDim.bodyWidthMm = 2.9; uDim.bodyHeightMm = 1.6;
                uDim.pins = {
                    {QStringLiteral("1"), QStringLiteral("PWM"),  -0.95, -1.2, 0.55, 0.9, 0.0, QStringLiteral("LED_GATE")},
                    {QStringLiteral("2"), QStringLiteral("GND"),   0.00, -1.2, 0.55, 0.9, 0.0, QStringLiteral("GND")},
                    {QStringLiteral("3"), QStringLiteral("KEY"),  +0.95, -1.2, 0.55, 0.9, 0.0, QStringLiteral("TOUCH_IN")},
                    {QStringLiteral("5"), QStringLiteral("VDD"),   0.00, +1.2, 0.55, 0.9, 0.0, ledSupplyNet}
                };
            } else {
                uDim.value = QStringLiteral("SGL8022W");
                uDim.footprint = QStringLiteral("SOP-8");
                uDim.lcscPart = QStringLiteral("C264516");
                uDim.description = QStringLiteral("触摸/按键无级 PWM 调光驱动 IC");
                uDim.bodyWidthMm = 5.0; uDim.bodyHeightMm = 4.0;
                uDim.pins = {
                    {QStringLiteral("2"), QStringLiteral("VDD"),  -0.635, -2.6, 0.6, 1.5, 0.0, ledSupplyNet},
                    {QStringLiteral("5"), QStringLiteral("TI"),   +1.905, +2.6, 0.6, 1.5, 0.0, QStringLiteral("TOUCH_IN")},
                    {QStringLiteral("6"), QStringLiteral("GND"),  +0.635, +2.6, 0.6, 1.5, 0.0, QStringLiteral("GND")},
                    {QStringLiteral("8"), QStringLiteral("OUT"),  -1.905, +2.6, 0.6, 1.5, 0.0, QStringLiteral("LED_GATE")}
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
    int batteryCapacityMah)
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
    const int ledCount = sim.branches.size();
    const int ledCols = qMax(1, qMin(6, ledCount));
    const int ledRows = (ledCount + ledCols - 1) / ledCols;
    const int svgW = 1040;
    const int svgH = qMax(540, 320 + ledRows * 115);

    QString s;
    s += QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%1\" height=\"%2\" viewBox=\"0 0 %1 %2\">\n").arg(svgW).arg(svgH);
    s += QStringLiteral("<rect width=\"100%\" height=\"100%\" fill=\"#1E1E1E\"/>\n");
    s += QStringLiteral("<rect x=\"14\" y=\"14\" width=\"%1\" height=\"%2\" rx=\"8\" fill=\"none\" stroke=\"#3D3D3D\" stroke-width=\"1.5\"/>\n").arg(svgW - 28).arg(svgH - 28);
    s += QStringLiteral("<text x=\"30\" y=\"42\" fill=\"#F3F3F3\" font-family=\"Microsoft YaHei, Segoe UI, sans-serif\" font-size=\"18\" font-weight=\"bold\">PCB_lightgraph 自动生成背光驱动原理图 (Stage 2)</text>\n");
    s += QStringLiteral("<text x=\"30\" y=\"64\" fill=\"#A8A8A8\" font-family=\"Microsoft YaHei, Segoe UI, sans-serif\" font-size=\"12\">尺寸: %1×%2 mm | 供电: %3 | 标称电流: %4 mA (%5 mW) | 元件数: %6 | 网络数: %7</text>\n")
        .arg(design.boardPhysicalMm.width(), 0, 'f', 1)
        .arg(design.boardPhysicalMm.height(), 0, 'f', 1)
        .arg(design.config.powerMode == BacklightAssemblyConfig::Usb5V ? QStringLiteral("USB Type-C 5V") : QStringLiteral("3.7V 锂电充放电"))
        .arg(sim.nominalCurrentMa, 0, 'f', 1)
        .arg(sim.nominalPowerMw, 0, 'f', 0)
        .arg(design.components.size())
        .arg(design.nets.size());

    // 模块 1：电源输入 & 充电区
    s += QStringLiteral("<rect x=\"30\" y=\"84\" width=\"460\" height=\"160\" rx=\"8\" fill=\"#252525\" stroke=\"#4A4A4A\" stroke-width=\"1.5\"/>\n");
    s += QStringLiteral("<text x=\"46\" y=\"108\" fill=\"#60CDFF\" font-family=\"Microsoft YaHei, Segoe UI\" font-size=\"13\" font-weight=\"bold\">1. 电源与充电管理模块 (Power Block)</text>\n");
    s += QStringLiteral("<rect x=\"50\" y=\"122\" width=\"120\" height=\"80\" rx=\"5\" fill=\"#2D2D2D\" stroke=\"#555555\"/>\n");
    s += QStringLiteral("<text x=\"110\" y=\"152\" text-anchor=\"middle\" fill=\"#F3F3F3\" font-size=\"12\" font-weight=\"bold\">J1 TYPE-C 6P</text>\n");
    s += QStringLiteral("<text x=\"110\" y=\"170\" text-anchor=\"middle\" fill=\"#A8A8A8\" font-size=\"10\">C2765186</text>\n");
    s += QStringLiteral("<text x=\"110\" y=\"188\" text-anchor=\"middle\" fill=\"#F0C36D\" font-size=\"10\">CC1/CC2 5.1kΩ</text>\n");
    s += QStringLiteral("<line x1=\"170\" y1=\"145\" x2=\"230\" y2=\"145\" stroke=\"#F08080\" stroke-width=\"2\"/>\n");
    s += QStringLiteral("<text x=\"182\" y=\"139\" fill=\"#F08080\" font-size=\"10\">VBUS</text>\n");

    if (design.config.powerMode == BacklightAssemblyConfig::BatteryLiPo) {
        s += QStringLiteral("<rect x=\"230\" y=\"122\" width=\"125\" height=\"80\" rx=\"5\" fill=\"#2D2D2D\" stroke=\"#60CDFF\"/>\n");
        s += QStringLiteral("<text x=\"292\" y=\"150\" text-anchor=\"middle\" fill=\"#F3F3F3\" font-size=\"12\" font-weight=\"bold\">%1</text>\n").arg(xmlEsc(BacklightAssembly::chargerIcName(design.config.chargerIc)));
        s += QStringLiteral("<text x=\"292\" y=\"168\" text-anchor=\"middle\" fill=\"#A8A8A8\" font-size=\"10\">RPROG=2kΩ (580mA)</text>\n");
        s += QStringLiteral("<line x1=\"355\" y1=\"145\" x2=\"395\" y2=\"145\" stroke=\"#F0C36D\" stroke-width=\"2\"/>\n");
        s += QStringLiteral("<rect x=\"395\" y=\"126\" width=\"82\" height=\"72\" rx=\"5\" fill=\"#2D2D2D\" stroke=\"#F0C36D\"/>\n");
        s += QStringLiteral("<text x=\"436\" y=\"156\" text-anchor=\"middle\" fill=\"#F0C36D\" font-size=\"11\" font-weight=\"bold\">J2 电池座</text>\n");
        s += QStringLiteral("<text x=\"436\" y=\"174\" text-anchor=\"middle\" fill=\"#A8A8A8\" font-size=\"10\">%1</text>\n").arg(xmlEsc(BacklightAssembly::batteryConnectorName(design.config.batteryConnector)));
    } else {
        s += QStringLiteral("<rect x=\"230\" y=\"128\" width=\"230\" height=\"68\" rx=\"5\" fill=\"#2A2A2A\" stroke=\"#555555\" stroke-dasharray=\"4 3\"/>\n");
        s += QStringLiteral("<text x=\"345\" y=\"158\" text-anchor=\"middle\" fill=\"#F3F3F3\" font-size=\"12\">5V 直供模式 (C1=10uF 去耦)</text>\n");
        s += QStringLiteral("<text x=\"345\" y=\"178\" text-anchor=\"middle\" fill=\"#A8A8A8\" font-size=\"10\">直连 LED 阳极供电母线</text>\n");
    }

    // 模块 2：触发与调光控制区
    s += QStringLiteral("<rect x=\"515\" y=\"84\" width=\"495\" height=\"160\" rx=\"8\" fill=\"#252525\" stroke=\"#4A4A4A\" stroke-width=\"1.5\"/>\n");
    s += QStringLiteral("<text x=\"531\" y=\"108\" fill=\"#F0C36D\" font-family=\"Microsoft YaHei, Segoe UI\" font-size=\"13\" font-weight=\"bold\">2. 触发与亮度控制模块 (Switch / PWM Driver)</text>\n");
    if (design.config.controlMode == BacklightAssemblyConfig::AlwaysOn) {
        s += QStringLiteral("<text x=\"760\" y=\"166\" text-anchor=\"middle\" fill=\"#DCDCDC\" font-size=\"13\">无开关常亮模式：LED 限流电阻直接回流至 GND</text>\n");
    } else if (design.config.controlMode == BacklightAssemblyConfig::SlideSwitch) {
        s += QStringLiteral("<rect x=\"560\" y=\"128\" width=\"200\" height=\"72\" rx=\"5\" fill=\"#2D2D2D\" stroke=\"#F0C36D\"/>\n");
        s += QStringLiteral("<text x=\"660\" y=\"158\" text-anchor=\"middle\" fill=\"#F3F3F3\" font-size=\"12\" font-weight=\"bold\">SW1 侧按物理拨动开关</text>\n");
        s += QStringLiteral("<text x=\"660\" y=\"178\" text-anchor=\"middle\" fill=\"#A8A8A8\" font-size=\"10\">C431540 · 串联主供电零静态功耗</text>\n");
    } else {
        const bool isTouch = (design.config.controlMode >= BacklightAssemblyConfig::CapacitiveTouchSwitch);
        s += QStringLiteral("<rect x=\"535\" y=\"124\" width=\"115\" height=\"76\" rx=\"5\" fill=\"#2D2A22\" stroke=\"#D4AF37\"/>\n");
        s += QStringLiteral("<text x=\"592\" y=\"156\" text-anchor=\"middle\" fill=\"#F0C36D\" font-size=\"11\" font-weight=\"bold\">%1</text>\n")
            .arg(isTouch ? QStringLiteral("TP1 沉金触摸区") : QStringLiteral("SW1 轻触按键"));
        s += QStringLiteral("<text x=\"592\" y=\"174\" text-anchor=\"middle\" fill=\"#DCDCDC\" font-size=\"10\">%1</text>\n")
            .arg(isTouch ? QStringLiteral("10×10mm 铜皮") : QStringLiteral("C318884"));
        s += QStringLiteral("<line x1=\"650\" y1=\"162\" x2=\"695\" y2=\"162\" stroke=\"#F0C36D\" stroke-width=\"2\"/>\n");
        s += QStringLiteral("<rect x=\"695\" y=\"124\" width=\"140\" height=\"76\" rx=\"5\" fill=\"#2D2D2D\" stroke=\"#60CDFF\"/>\n");
        s += QStringLiteral("<text x=\"765\" y=\"154\" text-anchor=\"middle\" fill=\"#F3F3F3\" font-size=\"11\" font-weight=\"bold\">%1</text>\n")
            .arg(xmlEsc(BacklightAssembly::dimmerIcName(design.config.dimmerIc)));
        s += QStringLiteral("<text x=\"765\" y=\"174\" text-anchor=\"middle\" fill=\"#A8A8A8\" font-size=\"10\">PWM → LED_GATE</text>\n");
        s += QStringLiteral("<line x1=\"835\" y1=\"162\" x2=\"875\" y2=\"162\" stroke=\"#6CCB5F\" stroke-width=\"2\"/>\n");
        s += QStringLiteral("<rect x=\"875\" y=\"124\" width=\"118\" height=\"76\" rx=\"5\" fill=\"#2D2D2D\" stroke=\"#6CCB5F\"/>\n");
        s += QStringLiteral("<text x=\"934\" y=\"154\" text-anchor=\"middle\" fill=\"#6CCB5F\" font-size=\"11\" font-weight=\"bold\">Q1 AO3400A</text>\n");
        s += QStringLiteral("<text x=\"934\" y=\"174\" text-anchor=\"middle\" fill=\"#A8A8A8\" font-size=\"10\">LED_SINK → GND</text>\n");
    }

    // 模块 3：LED 光源与独立限流支路阵列
    s += QStringLiteral("<rect x=\"30\" y=\"264\" width=\"980\" height=\"%1\" rx=\"8\" fill=\"#252525\" stroke=\"#4A4A4A\" stroke-width=\"1.5\"/>\n").arg(svgH - 294);
    s += QStringLiteral("<text x=\"46\" y=\"288\" fill=\"#6CCB5F\" font-family=\"Microsoft YaHei, Segoe UI\" font-size=\"13\" font-weight=\"bold\">3. 背光 LED 阵列与每路独立限流支路（共 %1 路 · 阻容封装 %2）</text>\n")
        .arg(ledCount).arg(BacklightAssembly::passivePackageName(design.config.passivePackage));

    if (ledCount == 0) {
        s += QStringLiteral("<text x=\"520\" y=\"390\" text-anchor=\"middle\" fill=\"#A0A0A0\" font-size=\"13\">当前尚未布灯，请先点击「按硬件规格自动排布光源」生成 LED 支路</text>\n");
    }
    for (int i = 0; i < ledCount; ++i) {
        const auto& br = sim.branches[i];
        const int col = i % ledCols;
        const int row = i / ledCols;
        const int bx = 48 + col * 158;
        const int by = 304 + row * 108;
        const QString strokeCol = (br.status == QStringLiteral("OVERLOAD")) ? QStringLiteral("#FF7A7A")
                                : (br.status == QStringLiteral("WARN") ? QStringLiteral("#F0C36D") : QStringLiteral("#4A4A4A"));
        s += QStringLiteral("<rect x=\"%1\" y=\"%2\" width=\"146\" height=\"94\" rx=\"6\" fill=\"#2D2D2D\" stroke=\"%3\" stroke-width=\"1.3\"/>\n")
            .arg(bx).arg(by).arg(strokeCol);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" fill=\"#F3F3F3\" font-size=\"11\" font-weight=\"bold\">%3 · %4</text>\n")
            .arg(bx + 10).arg(by + 20).arg(xmlEsc(br.ledRefDes), xmlEsc(br.colorName));
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" fill=\"#9ECBff\" font-size=\"10\">%3 = %4Ω</text>\n")
            .arg(bx + 10).arg(by + 40).arg(xmlEsc(br.resistorRefDes)).arg(br.resistorOhm);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" fill=\"#DCDCDC\" font-size=\"10\">Vf=%3V · I=%4mA</text>\n")
            .arg(bx + 10).arg(by + 58).arg(br.vLed, 0, 'f', 2).arg(br.iLedMa, 0, 'f', 1);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" fill=\"%3\" font-size=\"10\">Pr=%4mW [%5]</text>\n")
            .arg(bx + 10).arg(by + 78)
            .arg(br.status == QStringLiteral("OK") ? QStringLiteral("#6CCB5F") : strokeCol)
            .arg(br.resistorPowerMw, 0, 'f', 0).arg(xmlEsc(br.status));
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

    r.componentCount = design.components.size();
    for (const auto& c : design.components) {
        if (c.smtAssemble) ++r.smtComponentCount;
    }
    r.netCount = design.nets.size();
    r.ok = true;
    return r;
}

} // namespace BacklightCircuit
