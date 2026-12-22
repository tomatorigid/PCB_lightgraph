#include <QtTest>
#include <QImage>
#include <QPainter>
#include "ledlayoutengine.h"
#include "boardshape.h"

// 自动布灯回归测试：覆盖异形板框、遮罩尺寸失配与孔位穿线三类已修复缺陷。
class LedLayoutTests : public QObject {
    Q_OBJECT

private slots:
    void customOutlineConstrainsAutoLayout();
    void mismatchedMaskSizeKeepsTransmissionConstraint();
    void stripDoesNotCrossKeychainHole();
};

static QImage whiteImage(int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::white);
    return img;
}

void LedLayoutTests::customOutlineConstrainsAutoLayout()
{
    const QImage src = whiteImage(600, 400);
    BoardShapeConfig shape;
    // 仅左侧 30% 为板内区域（L 形/异形的简化代表）。
    shape.customOutlineNorm = { QPointF(0.0, 0.0), QPointF(0.3, 0.0),
                                QPointF(0.3, 1.0), QPointF(0.0, 1.0) };
    QVERIFY(shape.hasCustomOutline());

    LEDLayoutEngine engine;
    const QVector<LEDStrip> strips = engine.autoSuggestLEDs(src, QImage(), QImage(), 4, 20, shape);
    QVERIFY(!strips.isEmpty());
    for (const LEDStrip& s : strips) {
        QVERIFY2(s.start.x() <= 180 && s.end.x() <= 180,
                 qPrintable(QStringLiteral("strip escapes custom outline: (%1,%2)-(%3,%4)")
                                .arg(s.start.x()).arg(s.start.y()).arg(s.end.x()).arg(s.end.y())));
        QVERIFY(s.start.x() >= 0 && s.end.x() >= 0);
    }
}

void LedLayoutTests::mismatchedMaskSizeKeepsTransmissionConstraint()
{
    const QImage src = whiteImage(600, 400);
    QImage fullMask(600, 400, QImage::Format_RGB32);
    fullMask.fill(Qt::black);
    {
        QPainter p(&fullMask);
        p.fillRect(QRect(0, 0, 120, 120), Qt::white);
    }
    QImage halfMask(300, 200, QImage::Format_RGB32);
    halfMask.fill(Qt::black);
    {
        QPainter p(&halfMask);
        p.fillRect(QRect(0, 0, 60, 60), Qt::white);
    }

    LEDLayoutEngine engine;
    const QVector<LEDStrip> a = engine.autoSuggestLEDs(src, fullMask, QImage(), 3, 20, BoardShapeConfig());
    const QVector<LEDStrip> b = engine.autoSuggestLEDs(src, halfMask, QImage(), 3, 20, BoardShapeConfig());
    QVERIFY(!a.isEmpty());
    QVERIFY(!b.isEmpty());
    // 尺寸不同的遮罩按最近邻映射到源图坐标后，应与全尺寸遮罩得到一致结果，而不是丢弃约束铺满全图。
    QCOMPARE(b.size(), a.size());
    for (int i = 0; i < a.size(); ++i) {
        QCOMPARE(b[i].start, a[i].start);
        QCOMPARE(b[i].end, a[i].end);
    }
    for (const LEDStrip& s : a) {
        QVERIFY2(s.start.x() <= 120 && s.end.x() <= 120 && s.start.y() <= 120 && s.end.y() <= 120,
                 "auto layout escaped the transmissive window");
    }
}

void LedLayoutTests::stripDoesNotCrossKeychainHole()
{
    QImage src(1000, 1000, QImage::Format_RGB32);
    src.fill(Qt::black);
    {
        QPainter p(&src);
        p.fillRect(QRect(450, 0, 100, 1000), Qt::white);
    }
    BoardShapeConfig shape;
    shape.holeEnabled = true;
    shape.holePreset = BoardShapeConfig::Custom;
    shape.holePosXPct = 50;
    shape.holePosYPct = 50;
    shape.holeDiameterPct = 10;
    shape.holeMetalRing = false;

    LEDLayoutEngine engine;
    const QVector<LEDStrip> strips = engine.autoSuggestLEDs(src, QImage(), QImage(), 1, 20, shape);
    QVERIFY(!strips.isEmpty());
    const BoardShape::PixelGeometry geom = BoardShape::resolvePixelGeometry(shape, src.size(), false);
    QVERIFY(geom.holeRadius > 0.0);
    for (const LEDStrip& s : strips) {
        const float dist = LEDLayoutEngine::distanceToSegmentF(
            float(geom.holeCenter.x()), float(geom.holeCenter.y()),
            float(s.start.x()), float(s.start.y()), float(s.end.x()), float(s.end.y()));
        QVERIFY2(dist >= float(geom.holeRadius),
                 qPrintable(QStringLiteral("strip crosses hole: distance=%1 radius=%2 strip=(%3,%4)-(%5,%6)")
                                .arg(dist).arg(geom.holeRadius)
                                .arg(s.start.x()).arg(s.start.y()).arg(s.end.x()).arg(s.end.y())));
    }
}

QTEST_MAIN(LedLayoutTests)
#include "tst_led_layout.moc"
