#include "layergenerator.h"
#include <QPainter>
#include <QDebug>
#include "ledstrip.h"

static QString exportLayerLabel(const QString& key) {
    if (key == QStringLiteral("Top_Copper")) return QStringLiteral("顶层(Top_Copper)");
    if (key == QStringLiteral("Top_Mask")) return QStringLiteral("顶层阻焊层(Top_Mask)");
    if (key == QStringLiteral("Top_Silk")) return QStringLiteral("顶层丝印层(Top_Silk)");
    if (key == QStringLiteral("Bottom_Copper")) return QStringLiteral("底层(Bottom_Copper)");
    if (key == QStringLiteral("Bottom_Mask")) return QStringLiteral("底层阻焊层(Bottom_Mask)");
    if (key == QStringLiteral("Bottom_Silk")) return QStringLiteral("底层丝印层(Bottom_Silk)");
    return key;
}

LayerGenerator::LayerGenerator() {
}

LayerGenerator::~LayerGenerator() {
}

QImage LayerGenerator::getInvertedImage(const QImage& img) {
    QImage inv = img.copy();
    inv.invertPixels();
    return inv;
}

void LayerGenerator::applyEDACalibrationPatch(QImage& img) {
    int w = img.width();
    int h = img.height();

    // 左上角锚点
    img.setPixel(0, 0, 1);
    img.setPixel(0, 1, 0);
    img.setPixel(1, 0, 0);

    // 右下角锚点
    if (w > 1 && h > 1) {
        img.setPixel(w - 1, h - 1, 1);
        img.setPixel(w - 1, h - 2, 0);
        img.setPixel(w - 2, h - 1, 0);
    }
}

void LayerGenerator::generateLayers(
    const QImage& imgCopper,
    const QImage& imgMask,
    const QImage& imgSilk,
    const QImage& imgBottom,
    QMap<QString, QImage>& outLayers,
    bool colorSilk,
    bool isBackSide) {

    if (isBackSide) {
        outLayers["Bottom_Copper"] = getInvertedImage(imgCopper);
        outLayers["Bottom_Mask"] = getInvertedImage(imgMask);
        outLayers["Bottom_Silk"] = colorSilk ? imgSilk : getInvertedImage(imgSilk);
    } else {
        outLayers["Top_Copper"] = getInvertedImage(imgCopper);
        outLayers["Top_Mask"] = getInvertedImage(imgMask);
        outLayers["Top_Silk"] = colorSilk ? imgSilk : getInvertedImage(imgSilk);
        if (!imgBottom.isNull()) {
            outLayers["Bottom_Mask"] = getInvertedImage(imgBottom);
        }
    }
}

QImage LayerGenerator::generateLEDReferenceLayer(
    int width,
    int height,
    const QVector<LEDStrip>& ledStrips) {

    QImage imgLED_Export(width, height, QImage::Format_ARGB32);
    imgLED_Export.fill(Qt::transparent);

    QPainter painter(&imgLED_Export);
    painter.setRenderHint(QPainter::Antialiasing);

    for (const auto& s : ledStrips) {
        painter.setPen(QPen(s.color, width / 60, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(s.start, s.end);
    }
    painter.end();

    return imgLED_Export;
}

bool LayerGenerator::exportLayersToFiles(
    const QMap<QString, QImage>& layers,
    const QString& directory,
    const QString& finishName,
    const QVector<LEDStrip>& ledStrips,
    bool exportLedReference,
    bool colorSilk,
    const BoardShapeConfig* boardShape,
    const QSize& sourceArtSize) {

    if (directory.isEmpty()) {
        return false;
    }

    // 1. 导出所有生产层（彩色丝印模式下丝印层直接导出原图彩色 PNG，其余层反色 1-bit + EDA 锚点）
    QMapIterator<QString, QImage> i(layers);
    while (i.hasNext()) {
        i.next();
        if (i.value().isNull()) continue;

        const bool isSilkLayer = (i.key() == QStringLiteral("Top_Silk") || i.key() == QStringLiteral("Bottom_Silk"));
        if (colorSilk && isSilkLayer) {
            QString path = QString("%1/%2_%3_Color.png")
                .arg(directory)
                .arg(exportLayerLabel(i.key()))
                .arg(finishName);
            if (!i.value().save(path, "PNG")) {
                qWarning() << "Failed to save color silkscreen:" << path;
                return false;
            }
            continue;
        }

        // 转换为单色位图
        QImage exp = i.value().convertToFormat(QImage::Format_Mono);

        // 应用 EDA 锚点补丁
        applyEDACalibrationPatch(exp);

        QString path = QString("%1/%2_%3_Inverted.png")
            .arg(directory)
            .arg(exportLayerLabel(i.key()))
            .arg(finishName);

        if (!exp.save(path)) {
            qWarning() << "Failed to save:" << path;
            return false;
        }
    }

    // 2. 导出灯条参考层 (透明底色 RGBA，仅透光艺术画模式导出)
    int w = (layers.isEmpty()) ? 1024 : layers.first().width();
    int h = (layers.isEmpty()) ? 768 : layers.first().height();
    const QSize artSize = (sourceArtSize.isValid() && !sourceArtSize.isEmpty()) ? sourceArtSize : QSize(w, h);
    const BoardShape::PixelGeometry pg = (boardShape && boardShape->isActive())
        ? BoardShape::resolvePixelGeometry(*boardShape, artSize, false)
        : BoardShape::PixelGeometry{};

    if (exportLedReference) {
        QVector<LEDStrip> shiftedStrips = ledStrips;
        if (pg.holeExternalTab && (pg.padLeft != 0 || pg.padTop != 0)) {
            for (LEDStrip& s : shiftedStrips) {
                s.start += QPoint(pg.padLeft, pg.padTop);
                s.end += QPoint(pg.padLeft, pg.padTop);
            }
        }
        QImage imgLED_Export = generateLEDReferenceLayer(w, h, shiftedStrips);
        QString ledPath = directory + "/LED_Placement_Reference.png";

        if (!imgLED_Export.save(ledPath)) {
            qWarning() << "Failed to save LED reference:" << ledPath;
            return false;
        }
    }

    // 3. 若启用圆角、开孔或异形板框，额外导出标准矢量板框 DXF（可直接导入嘉立创 EDA 边框层）与参考 PNG
    if (boardShape && boardShape->isActive() && artSize.width() > 0 && artSize.height() > 0) {
        const QString dxfPath = directory + QStringLiteral("/板框与开孔(Board_Outline).dxf");
        if (!BoardShape::exportOutlineDxf(*boardShape, artSize, dxfPath)) {
            qWarning() << "Failed to save board outline DXF:" << dxfPath;
            return false;
        }
        const QImage outlineImg = BoardShape::generateOutlineReferenceImage(*boardShape, artSize);
        const QString outlinePngPath = directory + QStringLiteral("/板框与开孔参考(Board_Outline).png");
        if (outlineImg.isNull() || !outlineImg.save(outlinePngPath, "PNG")) {
            qWarning() << "Failed to save board outline PNG:" << outlinePngPath;
            return false;
        }
    }

    return true;
}

