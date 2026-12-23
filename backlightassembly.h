#ifndef BACKLIGHTASSEMBLY_H
#define BACKLIGHTASSEMBLY_H

#include "boardshape.h"
#include "ledstrip.h"

#include <QColor>
#include <QJsonObject>
#include <QPointF>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

/**
 * @brief 背光电路板、铜柱结构与硬件选型配置（阶段 1~3 共享唯一数据模型）
 *
 * 覆盖：
 * - 双板叠装结构：透光艺术板 + 短铜柱固定 + 背面驱动灯板
 * - 光源类型：贴片多点光源（0603/0805/2835）或市售固定规格 3V LED 灯丝（26/38/53mm）
 * - 供电方案：USB Type-C 5V 直供 / 锂电池 3.7V 充放电（可选充电 IC 与电池座）
 * - 触发调光：常亮 / 物理拨动开关 / 物理按键调光 / 电容触摸开关 / 电容触摸无级调光
 * - 可选器件封装（0603/0805/1206）与接口边缘位置、拼版方式
 */
struct BacklightAssemblyConfig {
    enum LightSourceMode {
        SmdPoint = 0,         // 多点贴片 LED（支持嘉立创 SMT）
        DiscreteFilament = 1, // 市售固定规格 3V LED 灯丝（26 / 38 / 53 mm）
        FreeStrip = 2         // 旧版自由长度灯棒（兼容模式）
    };

    enum SmdLedPackage {
        Smd0603 = 0,
        Smd0805 = 1,
        Smd2835 = 2
    };

    enum LedCatalogColor {
        WarmWhite2700K = 0,
        CoolWhite6500K = 1,
        Red = 2,
        Blue = 3,
        Pink = 4,
        Green = 5,
        CatalogColorCount = 6
    };

    enum PowerMode {
        Usb5V = 0,       // Type-C 5V 直供（含双 5.1kΩ CC 下拉）
        BatteryLiPo = 1  // 3.7V 锂电池充放电 + Type-C 5V 充电
    };

    enum ChargerIcModel {
        ChargerTP4056 = 0,   // SOP-8, 1A
        ChargerTP4057 = 1,   // SOT23-6, 500mA
        ChargerLGS4056H = 2  // SOP-8, 低压差
    };

    enum BatteryConnectorType {
        ConnPH20 = 0,       // PH2.0 2P 卧贴
        ConnMX125 = 1,      // MX1.25 2P 卧贴
        ConnSolderPads = 2  // 仅双焊盘（超薄直焊）
    };

    enum ControlMode {
        AlwaysOn = 0,              // 无开关（通电常亮）
        SlideSwitch = 1,           // 物理拨动开关（纯通断）
        TactileDimmer = 2,         // 物理轻触按键（开关 + 调光）
        CapacitiveTouchSwitch = 3, // 电容触摸（仅开关）
        CapacitiveTouchDimmer = 4  // 电容触摸（短按开关 + 长按无级调光）
    };

    enum DimmerIcModel {
        IcSGL8022W = 0, // SOP-8, 支持触摸/按键无级 PWM 调光
        IcTTP223 = 1,   // SOT23-6, 经典电容触摸开关
        IcEC190708 = 2  // SOT23-6, 物理轻触按键无级调光
    };

    enum PassivePackage {
        Pkg0603 = 0, // 0.1W
        Pkg0805 = 1, // 0.125W
        Pkg1206 = 2  // 0.25W
    };

    enum BoardEdge {
        EdgeBottom = 0,
        EdgeRight = 1,
        EdgeLeft = 2,
        EdgeTop = 3
    };

    enum StandoffSpec {
        StandoffM2 = 0,   // M2: Ø2.2mm 孔 / Ø4.5mm 六角铜柱
        StandoffM1_6 = 1  // M1.6: Ø1.8mm 孔 / Ø3.6mm 六角铜柱
    };

    enum PanelizeMode {
        DualIndependent = 0, // 独立双工程（同尺寸同孔位，规避异种拼版免费券限制）
        StampHolePanel = 1,  // 邮票孔拼版
        VCutPanel = 2        // V-Cut 拼版
    };

    bool enabled = false;                 // 启用双板背光电路与铜柱结构
    bool showDriverBoardIn3D = true;      // 在 3D 预览中显示铜柱 + 背面驱动电路板 + 关键器件占位
    bool linkRadiusToStandoff = true;     // 光学散射半径随铜柱高度物理联动

    // 铜柱结构
    int standoffSpec = StandoffM2;
    double standoffHeightMm = 4.0;        // 2.0 .. 10.0 mm
    int standoffCount = 4;                // 2 或 4 颗

    // 光源规格
    int lightSourceMode = SmdPoint;
    int smdPackage = Smd0805;
    bool allowFil26mm = true;             // 全长 26mm（发光 17mm, 3V 70mA）
    bool allowFil38mm = true;             // 全长 38mm（发光 30mm, 3V 90mA）
    bool allowFil53mm = true;             // 全长 53mm（发光 45mm, 3V 120mA）
    int fixedCatalogColor = -1;           // -1=按透光区自动匹配 6 色，0..5=全板统一指定现货色

    // 背面驱动电路硬件选型
    int powerMode = Usb5V;
    int chargerIc = ChargerTP4056;
    int batteryConnector = ConnPH20;
    bool includeBatteryProtection = false; // 板载 DW01A+8205A 保护（默认假定电池自带保护板）

    int controlMode = CapacitiveTouchDimmer;
    int dimmerIc = IcSGL8022W;
    int passivePackage = Pkg0805;

    int usbEdge = EdgeBottom;
    int usbPosPct = 50;                   // 15..85 (%)
    int controlEdge = EdgeRight;
    int controlPosPct = 65;               // 15..85 (%)

    int driverMaskColor = 4;              // 后板阻焊色索引（0蓝 1黑 2红 3绿 4白[推荐反光]）
    int panelizeMode = DualIndependent;

    bool operator==(const BacklightAssemblyConfig& o) const;
    bool operator!=(const BacklightAssemblyConfig& o) const { return !(*this == o); }

    QJsonObject toJson() const;
    static BacklightAssemblyConfig fromJson(const QJsonObject& obj);
};

namespace BacklightAssembly {

struct FilamentSpecInfo {
    int totalLengthMm = 38;
    int luminousLengthMm = 30;
    double nominalVoltageV = 3.0;
    int nominalCurrentMa = 90;
    double tubeDiameterMm = 1.8;
    QString label;
};

struct SmdPackageInfo {
    int id = 0;
    QString name;
    double lengthMm = 2.0;
    double widthMm = 1.25;
    double heightMm = 0.8;
    int nominalCurrentMa = 20;
};

struct CatalogColorInfo {
    int id = 0;
    QString nameZh;
    QString nameEn;
    QColor renderColor;
    double smdVf = 2.95;
    double filamentVf = 2.95;
};

struct ElectricalSummary {
    int ledCount = 0;
    int totalCurrentMa = 0;
    double supplyVoltageV = 5.0;
    double totalPowerMw = 0.0;
    int maxResistorPowerMw = 0;
    int recommendedResistorOhm = 0;
    QVector<int> colorCounts;       // size = CatalogColorCount
    int fil26Count = 0;
    int fil38Count = 0;
    int fil53Count = 0;
    QStringList warnings;
    QString summaryTextZh;
    QString summaryTextEn;
    QJsonObject toJson() const;
};

QVector<FilamentSpecInfo> allFilamentSpecs();
FilamentSpecInfo filamentSpecForLength(int totalLengthMm);
SmdPackageInfo smdPackageInfo(int smdPackage);
QVector<CatalogColorInfo> allCatalogColors();
CatalogColorInfo catalogColorInfo(int colorId);
int matchCatalogColor(const QColor& sampleRgb);

double standoffHoleDiameterMm(int standoffSpec);
double standoffOuterDiameterMm(int standoffSpec);
double passiveRatedPowerMw(int passivePackage);
QString passivePackageName(int passivePackage);
QString chargerIcName(int chargerIc);
QString dimmerIcName(int dimmerIc);
QString batteryConnectorName(int conn);

/**
 * @brief 获取板子真实物理尺寸（mm），若未在 BoardShapeConfig 指定则默认长边 100mm 等比推算
 */
QSizeF resolveBoardPhysicalMm(const BoardShapeConfig& boardShape, const QSize& artSize);

/**
 * @brief 自动规划 2 或 4 颗铜柱在正面原图坐标系中的归一化坐标 [0..1]×[0..1]，
 *        严格避开板框边缘、圆角、异形轮廓与钥匙链孔/槽
 */
QVector<QPointF> computeStandoffPositionsNorm(
    const BacklightAssemblyConfig& cfg,
    const BoardShapeConfig& boardShape,
    const QSize& artSize);

/**
 * @brief 按铜柱高度与光源类型计算推荐光学散射半径（像素）
 */
int computePhysicalLightRadiusPx(
    const BacklightAssemblyConfig& cfg,
    const BoardShapeConfig& boardShape,
    const QSize& artSize);

/**
 * @brief 计算当前布灯与硬件配置的实时电气摘要（电流、功率、E24 限流电阻阻值、过载/热点预警）
 */
ElectricalSummary computeElectricalSummary(
    const BacklightAssemblyConfig& cfg,
    const BoardShapeConfig& boardShape,
    const QSize& artSize,
    const QVector<LEDStrip>& leds);

} // namespace BacklightAssembly

#endif // BACKLIGHTASSEMBLY_H
