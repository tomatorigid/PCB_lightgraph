#ifndef BACKLIGHTCIRCUIT_H
#define BACKLIGHTCIRCUIT_H

#include "backlightassembly.h"
#include "boardshape.h"
#include "ledstrip.h"

#include <QColor>
#include <QImage>
#include <QJsonObject>
#include <QPointF>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

namespace BacklightCircuit {

struct PadSpec {
    QString pinNumber;
    QString pinName;
    double dxMm = 0.0;       // 相对器件中心偏移 (mm)
    double dyMm = 0.0;
    double widthMm = 1.0;
    double heightMm = 1.0;
    double drillMm = 0.0;    // 0 = SMD 贴片焊盘，>0 = 插件通孔
    QString netName;
};

struct CircuitComponent {
    QString refDes;          // 如 J1, U1, U2, Q1, SW1, TP1, D1..Dn, R1..Rm, C1..Ck, H1..H4
    QString value;           // 阻值/容值/型号/颜色规格
    QString category;        // "Connector" | "IC" | "MOSFET" | "Switch" | "TouchPad" | "LED" | "Filament" | "Resistor" | "Capacitor" | "Standoff"
    QString footprint;       // 如 "TYPE-C-SMD_6P", "SOP-8", "SOT-23-6", "R0805", "LED0805", "FILAMENT_38MM"
    QString lcscPart;        // 立创商城 C 编号（空表示非贴片/裸焊盘/通孔）
    QString description;     // 中文说明
    QString side;            // "Top" (朝向艺术板的光源面) | "Bottom" (朝外的背面驱动电路面) | "Both" (通孔铜柱)
    bool smtAssemble = true; // 是否进入嘉立创 SMT CPL 坐标表
    double xMm = 0.0;        // 相对板框左上角物理坐标 (mm)
    double yMm = 0.0;
    double rotationDeg = 0.0;
    double bodyWidthMm = 2.0;
    double bodyHeightMm = 1.25;
    int ledCatalogColorId = -1;
    int filamentLengthMm = 0;
    QVector<PadSpec> pins;

    QJsonObject toJson() const;
};

struct CircuitNet {
    QString name;            // 如 VBUS, VBAT, VCC_SYS, LED_SINK, LED_GATE, TOUCH_IN, GND, N_LED_1
    QString role;            // "Power" | "Ground" | "Signal" | "LedBranch"
    double minTraceWidthMm = 0.25;
    QStringList connectedPins; // "RefDes.Pin" 列表

    QJsonObject toJson() const;
};

struct CircuitDesign {
    BacklightAssemblyConfig config;
    QSizeF boardPhysicalMm;
    QVector<CircuitComponent> components;
    QVector<CircuitNet> nets;
    QStringList notes;

    QJsonObject toJson() const;
};

struct VoltageSweepPoint {
    double vSupply = 0.0;
    double totalCurrentMa = 0.0;
    double totalPowerMw = 0.0;
    double minLedRelBrightnessPct = 0.0;
    double maxLedRelBrightnessPct = 0.0;
};

struct LedBranchSimResult {
    QString ledRefDes;
    QString resistorRefDes;
    QString colorName;
    int resistorOhm = 0;
    double vLed = 0.0;
    double iLedMa = 0.0;
    double resistorPowerMw = 0.0;
    double resistorRatedMw = 125.0;
    double resistorMarginPct = 100.0; // <0 表示过载
    QString status;                   // "OK" | "WARN" | "OVERLOAD"
};

struct OpticalSimResult {
    bool valid = false;
    double uniformityPct = 0.0;       // 0..100%，越高越均匀（基于透光区 1 - CV）
    double minToMeanPct = 0.0;        // 最暗/均值比 (%)
    double hotspotRatio = 1.0;        // 峰值/均值比（>2.4 说明铜柱偏短易见亮斑）
    double darkAreaPct = 0.0;         // 照度低于峰值 25% 的透光面积占比 (%)
    QImage heatmapImage;              // 伪彩色朗伯体照度热力图（ARGB32）
    QStringList advice;
};

struct PcbThermalResult {
    bool valid = false;
    bool includeChargingHeat = false;
    double ambientTempC = 25.0;
    double maxTempC = 25.0;
    double avgTempC = 25.0;
    double maxDeltaTC = 0.0;
    QString hotspotRefDes;
    QString hotspotDetail;
    QImage thermalMapImage;           // 2D PCB 稳态温度场热力图（含板框、铜柱孔与器件丝印轮廓）
    QStringList advice;
};

struct SimulationResult {
    double nominalVoltageV = 5.0;
    double pwmDutyPct = 100.0;
    int batteryCapacityMah = 1000;

    double nominalCurrentMa = 0.0;
    double nominalPowerMw = 0.0;
    double estimatedTempRiseC = 0.0;
    double runtimeHoursFull = 0.0;
    double runtimeHours50Pct = 0.0;

    QVector<VoltageSweepPoint> sweep;
    QVector<LedBranchSimResult> branches;
    OpticalSimResult optical;
    PcbThermalResult thermal;
    QStringList warnings;

    QJsonObject toJson() const;
};

struct Stage2ExportResult {
    bool ok = false;
    QString error;
    QString outputDir;
    QString bomCsvPath;
    QString cplCsvPath;
    QString spiceCirPath;
    QString schematicSvgPath;
    QString schematicEsch2Path;
    QString netlistJsonPath;
    QString heatmapPngPath;
    QString thermalPngPath;
    int componentCount = 0;
    int smtComponentCount = 0;
    int netCount = 0;

    QJsonObject toJson() const;
};

/**
 * @brief 确定性生成完整背光驱动电路设计（含立创标准料号、双面布局坐标、精确焊盘与完整网表）
 */
CircuitDesign generateDesign(
    const BacklightAssemblyConfig& cfg,
    const BoardShapeConfig& boardShape,
    const QSize& artSize,
    const QVector<LEDStrip>& leds);

/**
 * @brief 实时运行非线性 LED 伏安曲线 + 供电电压扫描 + 稳态热估算 + 朗伯体光学均匀度热力图仿真
 */
SimulationResult runSimulation(
    const CircuitDesign& design,
    const QImage& bottomMask,
    const QImage& copperMask,
    const BoardShapeConfig& boardShape,
    const QVector<LEDStrip>& leds,
    double pwmDutyPct = 100.0,
    int batteryCapacityMah = 1000,
    bool includeChargingHeat = false);

/**
 * @brief 导出嘉立创 SMT 标准 BOM CSV、CPL 贴片坐标 CSV、SPICE .cir 网表、矢量原理图 SVG、
 *        符合 lceda-pro 4.1.126 规范的 .esch2 原理图、JSON 网表及光学热力图 PNG
 */
Stage2ExportResult exportStage2Package(
    const CircuitDesign& design,
    const SimulationResult& sim,
    const QString& outputDirectory,
    const QString& projectName = QStringLiteral("Backlight_Driver"));

QString buildBomCsvText(const CircuitDesign& design);
QString buildCplCsvText(const CircuitDesign& design);
QString buildSpiceNetlistText(const CircuitDesign& design, double pwmDutyPct = 100.0);
QString buildSchematicSvgText(const CircuitDesign& design, const SimulationResult& sim);
QString buildDriverEsch2Text(const CircuitDesign& design, const QString& schematicUuid = QString());

} // namespace BacklightCircuit

#endif // BACKLIGHTCIRCUIT_H
