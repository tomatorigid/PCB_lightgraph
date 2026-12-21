#include <QtTest>
#include <QImage>
#include "ledlayoutengine.h"

// renderCompositeWithLEDs 的遮罩契约：尺寸不符或非 32 位格式都不得越界读/错位读。
class LedCompositeMaskTests : public QObject {
    Q_OBJECT
private slots:
    void smallerMaskDoesNotCorrupt();
    void grayscaleMaskIsAccepted();
    void nullMasksStillWork();
    void masksActuallyGateTheLight();
};

static QImage grayCanvas(int w, int h, int v)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(v, v, v));
    return img;
}

static QVector<LEDStrip> oneStrip()
{
    LEDStrip s;
    s.start = QPoint(40, 40);
    s.end = QPoint(120, 40);
    s.radius = 30;
    s.color = QColor(255, 240, 200);
    return QVector<LEDStrip>{s};
}

void LedCompositeMaskTests::smallerMaskDoesNotCorrupt()
{
    QImage comp = grayCanvas(160, 120, 30);
    // 遮罩只有一半大小：旧实现会越界读 composite 之外的行。
    QImage smallCopper = grayCanvas(80, 60, 0);
    QImage smallBottom = grayCanvas(80, 60, 255);
    LEDLayoutEngine engine;
    engine.renderCompositeWithLEDs(comp, oneStrip(), 30, smallCopper, smallBottom, true, 200, false);
    // 不崩溃、尺寸不变、且灯带区域被提亮
    QCOMPARE(comp.size(), QSize(160, 120));
    QVERIFY(qGray(comp.pixel(80, 40)) > qGray(grayCanvas(160, 120, 30).pixel(80, 40)));
}

void LedCompositeMaskTests::grayscaleMaskIsAccepted()
{
    QImage comp = grayCanvas(120, 120, 20);
    // Grayscale8 遮罩：旧实现按 QRgb(4 字节) 步长读 8 位数据，判定值完全错误。
    QImage grayMask(120, 120, QImage::Format_Grayscale8);
    grayMask.fill(0);
    LEDLayoutEngine engine;
    engine.renderCompositeWithLEDs(comp, oneStrip(), 25, grayMask, QImage(), true, 255, false);
    QCOMPARE(comp.size(), QSize(120, 120));
    QVERIFY(qGray(comp.pixel(80, 40)) > 20);
}

void LedCompositeMaskTests::nullMasksStillWork()
{
    QImage comp = grayCanvas(100, 100, 10);
    LEDLayoutEngine engine;
    engine.renderCompositeWithLEDs(comp, oneStrip(), 20, QImage(), QImage(), true, 180, false);
    QCOMPARE(comp.size(), QSize(100, 100));
    QVERIFY(qGray(comp.pixel(80, 40)) > 10);
}

// 上面三个用例只断言「不崩溃 + 变亮」：把 normalizeMask 整个删掉它们照样通过，等于没守住契约。
// 这条直接断言**门控语义**（铜层灰>128 挡光、底层灰<128 挡光）。
// 两个容易踩的点：① 本函数在 `!showOverlay && !forceShowOutlines` 时**直接 return**，
// 所以必须开 overlay 才有透光；② overlay 会沿灯条画指示线，取样点不能落在线上
// （灯条在 y=40，取 (80,50)：距线段 10px、仍在半径 30 内，衰减 0.667）。
void LedCompositeMaskTests::masksActuallyGateTheLight()
{
    const int W = 160, H = 120;
    const QPoint at(80, 50);                 // 灯条下方 10px：避开 overlay 指示线
    const int baseLum = qGray(grayCanvas(W, H, 30).pixel(at));

    // 用半尺寸遮罩覆盖「尺寸不符也要能工作」这一现实场景。
    // 局限（如实记录）：均匀遮罩**无法**区分「做了缩放」与「越界读到同值像素」，
    // 所以本用例守的是**门控语义**，不是 normalizeMask 的缩放分支本身
    // （变异验证：删掉 normalizeMask 后本用例仍通过）。
    const int SW = 80, SH = 60;
    const QImage noCopperS   = grayCanvas(SW, SH, 0);
    const QImage fullCopperS = grayCanvas(SW, SH, 255);
    const QImage openBottomS = grayCanvas(SW, SH, 255);
    const QImage shutBottomS = grayCanvas(SW, SH, 0);

    LEDLayoutEngine engine;
    auto render = [&](const QImage& copper, const QImage& bottom) {
        QImage img = grayCanvas(W, H, 30);
        engine.renderCompositeWithLEDs(img, oneStrip(), 30, copper, bottom,
                                       /*showOverlay=*/true, 200, /*forceShowOutlines=*/false);
        return qGray(img.pixel(at));
    };

    const int clearLum  = render(noCopperS,   openBottomS);
    const int copperLum = render(fullCopperS, openBottomS);
    const int bottomLum = render(noCopperS,   shutBottomS);

    QVERIFY2(clearLum > baseLum + 5, "无铜且底层开窗时必须被点亮");
    QVERIFY2(copperLum <= baseLum + 1, "顶层铜挡住时不得透光");
    QVERIFY2(bottomLum <= baseLum + 1, "底层未开窗时不得透光");
    QVERIFY2(clearLum > copperLum + 5, "两种遮罩下亮度必须显著不同（否则遮罩没起作用）");

    // 灰度格式遮罩：8 位/像素若被当成 QRgb(4 字节) 读，门控结果会完全错。
    QImage grayOpen(W, H, QImage::Format_Grayscale8);  grayOpen.fill(255);
    QImage grayShut(W, H, QImage::Format_Grayscale8);  grayShut.fill(0);
    const int grayOpenLum = render(noCopperS, grayOpen);
    const int grayShutLum = render(noCopperS, grayShut);
    QVERIFY2(grayOpenLum > baseLum + 5, "灰度格式的『开窗』遮罩必须被正确识别");
    QVERIFY2(grayShutLum <= baseLum + 1, "灰度格式的『挡光』遮罩必须被正确识别");
}

QTEST_MAIN(LedCompositeMaskTests)
#include "tst_led_composite_mask.moc"
