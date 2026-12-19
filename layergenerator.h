#ifndef LAYERGENERATOR_H
#define LAYERGENERATOR_H

#include <QImage>
#include <QMap>
#include <QString>
#include <QVector>
#include "ledstrip.h"
#include "boardshape.h"

/**
 * @brief 生产层生成和导出
 * 负责生成反色位图和灯条参考图
 */
class LayerGenerator {
public:
    LayerGenerator();
    ~LayerGenerator();

    /**
     * @brief 从处理后的图像生成各生产层
     * @param colorSilk 彩色丝印模式下丝印层保留原图彩色（不反色）
     * @param isBackSide 双面艺术画背面模式生成 Bottom_Copper / Bottom_Mask / Bottom_Silk
     */
    void generateLayers(
        const QImage& imgCopper,
        const QImage& imgMask,
        const QImage& imgSilk,
        const QImage& imgBottom,
        QMap<QString, QImage>& outLayers,
        bool colorSilk = false,
        bool isBackSide = false
    );

    /**
     * @brief 导出所有层为文件
     * @param layers 生产层集合
     * @param directory 导出目录
     * @param finishName 表面处理工艺名称 (ENIG/HASL/OSP)
     * @param ledStrips LED 灯条数据
     * @param exportLedReference 是否导出 LED 灯条参考图（双面艺术画关闭）
     * @param colorSilk 是否为彩色丝印模式（丝印层直接导出原图彩色 PNG）
     * @return 导出成功返回 true
     */
    bool exportLayersToFiles(
        const QMap<QString, QImage>& layers,
        const QString& directory,
        const QString& finishName,
        const QVector<LEDStrip>& ledStrips,
        bool exportLedReference = true,
        bool colorSilk = false,
        const BoardShapeConfig* boardShape = nullptr,
        const QSize& sourceArtSize = QSize()
    );

    /**
     * @brief 获取反色图像
     */
    static QImage getInvertedImage(const QImage& img);

    /**
     * @brief 生成 LED 参考层图像
     */
    static QImage generateLEDReferenceLayer(
        int width,
        int height,
        const QVector<LEDStrip>& ledStrips
    );

private:
    /**
     * @brief 为 EDA 锚点补丁
     */
    static void applyEDACalibrationPatch(QImage& img);
};

#endif // LAYERGENERATOR_H

