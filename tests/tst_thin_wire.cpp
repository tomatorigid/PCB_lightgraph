#include <QtTest>
#include <QImage>
#include <QPainter>
#include "edgesmoother.h"

// 细走线保留回归：曲线边缘的“细组件补回”判据曾退化为布尔阈值，
// 导致 3px 走线被半径 4 的平滑完全抹掉（实测 264→0 像素）。本组用例锁定该行为。
class ThinWireTests : public QObject {
    Q_OBJECT
private slots:
    void twoPixelWireSurvives();
    void threePixelWireSurvives();
    void fivePixelWireSurvives();
    void thickBlockStillGetsRounded();
};

static QImage blackCanvas(int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::black);
    return img;
}

static int whiteCount(const QImage &img, const QRect &area)
{
    int n = 0;
    for (int y = area.top(); y <= area.bottom(); ++y)
        for (int x = area.left(); x <= area.right(); ++x)
            if (qGray(img.pixel(x, y)) > 128) ++n;
    return n;
}

static void runSmoothing(QImage &layer, int radius)
{
    QVector<QImage *> layers{&layer};
    EdgeSmoother::apply(layers, nullptr, radius);
}

void ThinWireTests::twoPixelWireSurvives()
{
    QImage layer = blackCanvas(128, 128);
    {
        QPainter p(&layer);
        p.fillRect(QRect(20, 63, 88, 2), Qt::white);
    }
    const QRect area(20, 63, 88, 2);
    const int before = whiteCount(layer, area);
    QVERIFY(before > 0);
    runSmoothing(layer, 4);
    QVERIFY2(whiteCount(layer, area) >= before * 0.75,
             qPrintable(QStringLiteral("2px wire lost: %1 -> %2").arg(before).arg(whiteCount(layer, area))));
}

void ThinWireTests::threePixelWireSurvives()
{
    QImage layer = blackCanvas(128, 128);
    {
        QPainter p(&layer);
        p.fillRect(QRect(20, 62, 88, 3), Qt::white);
    }
    const QRect area(20, 62, 88, 3);
    const int before = whiteCount(layer, area);
    QVERIFY(before > 0);
    runSmoothing(layer, 4);
    const int after = whiteCount(layer, area);
    // 3px 走线在 PCB 上常见；修复前会整条消失（after == 0）。
    QVERIFY2(after >= before * 0.75,
             qPrintable(QStringLiteral("3px wire lost: %1 -> %2 of %3").arg(before).arg(after).arg(before)));
}

void ThinWireTests::fivePixelWireSurvives()
{
    QImage layer = blackCanvas(128, 128);
    {
        QPainter p(&layer);
        p.fillRect(QRect(20, 61, 88, 5), Qt::white);
    }
    const QRect area(20, 61, 88, 5);
    const int before = whiteCount(layer, area);
    runSmoothing(layer, 4);
    const int after = whiteCount(layer, area);
    QVERIFY2(after >= before * 0.85,
             qPrintable(QStringLiteral("5px wire lost: %1 -> %2").arg(before).arg(after)));
}

void ThinWireTests::thickBlockStillGetsRounded()
{
    // 细线保护不能把大色块也钉回原形：64×64 实心块的角必须被圆掉。
    QImage layer = blackCanvas(96, 96);
    {
        QPainter p(&layer);
        p.fillRect(QRect(16, 16, 64, 64), Qt::white);
    }
    runSmoothing(layer, 4);
    QVERIFY(qGray(layer.pixel(48, 48)) > 128);
    QVERIFY2(qGray(layer.pixel(16, 16)) < 128, "thick block corner was not rounded");
}

QTEST_MAIN(ThinWireTests)
#include "tst_thin_wire.moc"
