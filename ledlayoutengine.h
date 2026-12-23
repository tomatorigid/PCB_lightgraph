#ifndef LEDLAYOUTENGINE_H
#define LEDLAYOUTENGINE_H

#include <QImage>
#include <QColor>
#include <QVector>
#include <QPoint>
#include <QMap>
#include "ledstrip.h"
#include "boardshape.h"
#include "backlightassembly.h"

/**
 * @brief LED 灯条布置引擎
 * 负责基于透光区域（底层开窗 + 顶层无铜）的自动布灯与清晰透光渲染
 */
class LEDLayoutEngine {
public:
    LEDLayoutEngine();
    ~LEDLayoutEngine();

    /**
     * @brief 兼容旧接口：仅依据源图自动建议灯条位置
     */
    QVector<LEDStrip> autoSuggestLEDs(
        const QImage& srcImage,
        int targetCount,
        int ledRadius
    );

    /**
     * @brief 新版自动布灯：结合底层透光开窗、顶层铜遮挡与板框外形，
     *        通过加权聚类 + 主轴 PCA 拟合细长灯条位置、方向、长度与发光色
     */
    QVector<LEDStrip> autoSuggestLEDs(
        const QImage& srcImage,
        const QImage& bottomMask,
        const QImage& copperMask,
        int targetCount,
        int ledRadius,
        const BoardShapeConfig& boardShape = BoardShapeConfig()
    );

    /**
     * @brief 双板背光装配模式自动布灯：
     *        - SmdPoint：多点贴片 LED 阵列（避开铜柱孔与挂孔，自动匹配 6 种现货颜色）
     *        - DiscreteFilament：严格按市售 26/38/53 mm 物理规格做离散模板放置（含焊盘余量与避让）
     *        - FreeStrip：兼容旧版自由长度细灯条
     */
    QVector<LEDStrip> autoSuggestForAssembly(
        const QImage& srcImage,
        const QImage& bottomMask,
        const QImage& copperMask,
        int targetCount,
        int ledRadius,
        const BoardShapeConfig& boardShape,
        const BacklightAssemblyConfig& assemblyCfg
    );

    /**
     * @brief 计算点到线段的距离
     */
    static float distanceToSegment(QPoint p, QPoint v, QPoint w);
    static float distanceToSegmentF(float px, float py, float vx, float vy, float wx, float wy);

    /**
     * @brief 物理薄板透射衰减曲线（紧致清晰，无雾状光晕）
     */
    static float computeBacklightAttenuation(float distancePx, float radiusPx);

    /**
     * @brief 获取 LED 预览图
     */
    static QImage generateLEDPreviewImage(
        int width,
        int height,
        const QVector<LEDStrip>& ledStrips
    );

    /**
     * @brief 绘制带清晰透光效果的 2D 合成图
     */
    void renderCompositeWithLEDs(
        QImage& composite,
        const QVector<LEDStrip>& ledStrips,
        int ledRadius,
        const QImage& copperMask,
        const QImage& bottomMask,
        bool showOverlay,
        int centerAlpha,
        bool forceShowOutlines
    );
};

#endif // LEDLAYOUTENGINE_H
