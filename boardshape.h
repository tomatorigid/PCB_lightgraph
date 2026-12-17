#ifndef BOARDSHAPE_H
#define BOARDSHAPE_H

#include <QColor>
#include <QImage>
#include <QJsonObject>
#include <QPainterPath>
#include <QPointF>
#include <QSize>
#include <QString>
#include <QVector>
#include <cmath>

/**
 * @brief 板框外形配置：圆角半径与钥匙链孔（全板共享，正反面物理贯通对齐）
 */
struct BoardShapeConfig {
    enum HolePreset {
        TopCenter = 0,
        TopLeft = 1,
        TopRight = 2,
        LeftCenter = 3,
        RightCenter = 4,
        BottomCenter = 5,
        BottomLeft = 6,
        BottomRight = 7,
        Custom = 8
    };

    // 圆角半径：占短边 min(W,H) 的百分比（0..50，0=直角，50=完整半圆/圆形）
    int cornerRadiusPct = 0;

    // 真实物理板尺寸（mm，0 表示未指定、导出时按默认长边 100mm 推算）
    double physicalWidthMm = 0.0;
    double physicalHeightMm = 0.0;

    // 自定义外轮廓多边形（例如从 DXF 导入的任意异形板框），以正面归一化坐标 [0..1]×[0..1] 存储（Y 轴向下）
    // 非空（>= 3 点）时优先生效，覆盖圆角矩形外轮廓
    QVector<QPointF> customOutlineNorm;

    // 钥匙链孔参数（坐标均以正面左上角为原点定义，背面自动水平镜像对齐）
    bool holeEnabled = false;
    int holePreset = TopCenter;
    int holePosXPct = 50;      // 0..100 (% of width)
    int holePosYPct = 10;      // 0..100 (% of height)
    int holeDiameterPct = 6;   // 2..25 (% of short side)
    bool holeMetalRing = true; // true=PTH 金属包边环（沉金/OSP/喷锡），false=NPTH 无金属光孔
    int holeRingWidthPct = 2;  // 1..10 (% of short side)

    bool hasCustomOutline() const {
        return customOutlineNorm.size() >= 3;
    }

    bool isActive() const {
        return cornerRadiusPct > 0 || holeEnabled || hasCustomOutline();
    }

    bool operator==(const BoardShapeConfig& o) const {
        if (cornerRadiusPct != o.cornerRadiusPct
            || holeEnabled != o.holeEnabled
            || holePreset != o.holePreset
            || holePosXPct != o.holePosXPct
            || holePosYPct != o.holePosYPct
            || holeDiameterPct != o.holeDiameterPct
            || holeMetalRing != o.holeMetalRing
            || holeRingWidthPct != o.holeRingWidthPct
            || std::abs(physicalWidthMm - o.physicalWidthMm) > 1e-4
            || std::abs(physicalHeightMm - o.physicalHeightMm) > 1e-4
            || customOutlineNorm.size() != o.customOutlineNorm.size()) {
            return false;
        }
        for (int i = 0; i < customOutlineNorm.size(); ++i) {
            if (std::abs(customOutlineNorm[i].x() - o.customOutlineNorm[i].x()) > 1e-5
                || std::abs(customOutlineNorm[i].y() - o.customOutlineNorm[i].y()) > 1e-5) {
                return false;
            }
        }
        return true;
    }
    bool operator!=(const BoardShapeConfig& o) const { return !(*this == o); }

    QJsonObject toJson() const;
    static BoardShapeConfig fromJson(const QJsonObject& obj);
    static bool validateJson(const QJsonObject& obj);
};

namespace BoardShape {

struct PixelGeometry {
    int width = 0;
    int height = 0;
    double cornerRadius = 0.0;
    bool holeEnabled = false;
    QPointF holeCenter;      // 当前面坐标系下的圆心（若 mirrorX=true，已水平镜像到背面）
    double holeRadius = 0.0;
    bool metalRing = false;
    double ringOuterRadius = 0.0;
};

/**
 * @brief 根据预设位置计算安全的钥匙链孔坐标（百分比 0..100），自动避开圆角边缘
 */
void computePresetHolePercent(
    const BoardShapeConfig& cfg,
    const QSize& refSize,
    int& outXPct,
    int& outYPct);

/**
 * @brief 将百分比配置解析为像素几何（mirrorX=true 用于双面背面或水平镜像背面）
 */
PixelGeometry resolvePixelGeometry(
    const BoardShapeConfig& cfg,
    const QSize& size,
    bool mirrorX = false);

/**
 * @brief 有符号距离函数：返回点 (x,y) 到圆角矩形边界的有符号距离（<=0 表示在板内，>0 表示在板外）
 */
double roundedRectSdf(double x, double y, double w, double h, double r);

/**
 * @brief 将圆角外裁剪、钥匙链孔开孔与可选金属包边环应用到四层未反色生产图与 2D 合成图
 * @param colorSilk 彩色丝印模式下，丝印层为原图彩色，外圆角与孔内输出透明（ARGB32）
 */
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
    QImage& imgComp);

/**
 * @brief 将圆角与贯通孔应用到 2D 合成展示图（用于透光艺术画背面预览等）
 */
void applyToBacklitBackComposite(
    const BoardShapeConfig& cfg,
    const QColor& metalColor,
    const QColor& bgColor,
    QImage& backComposite);

/**
 * @brief 仅在 3D 表面贴图上叠加金属包边环（不往圆角外或 NPTH 孔内填充深色背景，杜绝 GL_LINEAR 采样黑边）
 */
void stamp3DMetalRing(
    const BoardShapeConfig& cfg,
    bool mirrorX,
    const QColor& metalColor,
    QImage& imgComp3D);

/**
 * @brief 仅将圆角外与孔内区域裁成 2D 背景色（用于灯光叠加后清理越界的虚线与光晕）
 */
void clipCompositeCutoutOnly(
    const BoardShapeConfig& cfg,
    bool mirrorX,
    const QColor& bgColor,
    QImage& imgComp);

/**
 * @brief 生成板框与开孔参考图 PNG（与导出层同像素尺寸，含外圆角轮廓与钥匙链孔轮廓）
 */
QImage generateOutlineReferenceImage(
    const BoardShapeConfig& cfg,
    const QSize& size);

/**
 * @brief 从 ASCII DXF 文件解析最大闭合外轮廓（支持 LWPOLYLINE 含凸度圆弧、POLYLINE/VERTEX、LINE、ARC、CIRCLE、SPLINE）
 */
struct DxfOutlineResult {
    bool ok = false;
    QString error;
    double widthMm = 0.0;
    double heightMm = 0.0;
    QVector<QPointF> outlineNorm; // 归一化至 [0..1]×[0..1]，Y 轴向下
};

DxfOutlineResult parseDxfOutline(const QString& dxfFilePath);

/**
 * @brief 从带透明通道（Alpha）的图片自动提取闭合异形外轮廓（支持多孤岛识别与点击选择目标主体）
 */
struct AlphaIsland {
    int id = 0;
    double areaPx = 0.0;            // 工作网格下的面积（用于排序）
    QRectF contentRectNorm;         // 该孤岛含外扩边距的紧密包围盒（原图归一化坐标）
    double aspectRatio = 1.0;       // 该孤岛包围盒真实物理宽高比（W / H）
    QVector<QPointF> outlineInImageNorm; // 原图归一化坐标下的闭合外轮廓（用于画布多孤岛展示与点击命中）
    QVector<QPointF> outlineNorm;        // 归一化至 contentRectNorm 内部 [0..1]×[0..1] 的闭合板框轮廓（Y 轴向下）
};

struct AlphaOutlineResult {
    bool ok = false;
    bool hasTransparency = false;
    QString error;
    QVector<AlphaIsland> islands;   // 按面积从大到小排列的全部有效孤岛（默认选 islands[0]）
    int selectedIndex = 0;

    // 便捷访问当前选中孤岛（兼容单主体调用）
    QRectF contentRectNorm;
    double aspectRatio = 1.0;
    QVector<QPointF> outlineNorm;
};

/**
 * @param image 源图（需带 Alpha 通道，如透明 PNG / WebP）
 * @param expandRatio 外扩留边比例（相对原图长边，0.0=严丝合缝贴边，0.015≈100mm板外扩1.5mm）
 * @param smoothLevel 平滑与简化强度（0..10，默认 4：平滑无锯齿且顶点数精简适合 PCB 铣边）
 * @param alphaThreshold 判定不透明主体的 Alpha 阈值（1..254，默认 96）
 */
AlphaOutlineResult extractOutlineFromAlpha(
    const QImage& image,
    double expandRatio = 0.012,
    int smoothLevel = 4,
    int alphaThreshold = 96);

/**
 * @brief 快速检测图像是否包含有效透明背景（既有透明区又有不透明主体）
 */
bool hasUsableAlphaTransparency(const QImage& image, int alphaThreshold = 96);

/**
 * @brief 构造板框外轮廓 QPainterPath（优先使用 customOutlineNorm，否则按圆角矩形）
 */
QPainterPath buildOutlinePath(
    const BoardShapeConfig& cfg,
    const QSize& size,
    bool mirrorX = false);

/**
 * @brief 导出标准 ASCII R12 DXF 矢量板框与开孔文件（LINE + ARC + CIRCLE，层名 BoardOutLine）
 *        可直接导入嘉立创 EDA（标准版/专业版）、KiCad、Altium 等边框层
 */
bool exportOutlineDxf(
    const BoardShapeConfig& cfg,
    const QSize& size,
    const QString& filePath,
    double longEdgeMm = 100.0);

} // namespace BoardShape

#endif // BOARDSHAPE_H
