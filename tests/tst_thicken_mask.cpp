#include <QtTest>
#include <QImage>
#include "edgesharpener.h"

// AUD-15 回归：thickenMask 的“加粗宽度”必须等于传入的 width。
// 旧实现用对称圆盘核（radius = width/2），偶数宽度会加粗成 width+1；
// 奇数宽度则本来就正确，修复后必须保持不变。
class ThickenMaskTests : public QObject {
    Q_OBJECT
private slots:
    void evenWidthThickensExactly();
    void oddWidthUnchanged();
    void singlePixelStaysSingleForWidthThree();
};

// 在 64x64 画布中心放一个孤立像素，加粗后量出前景包围盒边长。
static int thickenedExtent(int width)
{
    QImage mask(64, 64, QImage::Format_Grayscale8);
    mask.fill(0);
    mask.scanLine(32)[32] = 255;
    const QImage out = EdgeSharpener::thickenMask(mask, width, 100);
    if (out.isNull()) return -1;
    int minX = out.width(), maxX = -1, minY = out.height(), maxY = -1;
    for (int y = 0; y < out.height(); ++y) {
        const uchar *line = out.constScanLine(y);
        for (int x = 0; x < out.width(); ++x) {
            if (!line[x]) continue;
            minX = qMin(minX, x); maxX = qMax(maxX, x);
            minY = qMin(minY, y); maxY = qMax(maxY, y);
        }
    }
    if (maxX < 0) return 0;
    // 单点核覆盖应当近似方形；返回较大的那个方向边长作为“实际加粗宽度”。
    return qMax(maxX - minX + 1, maxY - minY + 1);
}

void ThickenMaskTests::evenWidthThickensExactly()
{
    // 偶数宽度：旧实现给 4→5、6→7、8→9；修复后应精确等于目标宽度。
    QCOMPARE(thickenedExtent(2), 2);
    QCOMPARE(thickenedExtent(4), 4);
    QCOMPARE(thickenedExtent(6), 6);
    QCOMPARE(thickenedExtent(8), 8);
}

void ThickenMaskTests::oddWidthUnchanged()
{
    // 奇数宽度旧实现已正确，修复不得改变。
    QCOMPARE(thickenedExtent(3), 3);
    QCOMPARE(thickenedExtent(5), 5);
    QCOMPARE(thickenedExtent(7), 7);
    QCOMPARE(thickenedExtent(9), 9);
}

void ThickenMaskTests::singlePixelStaysSingleForWidthThree()
{
    // width<=1 时直接返回原图（不复制）；width=3 时中心像素必须在结果里。
    QImage mask(8, 8, QImage::Format_Grayscale8);
    mask.fill(0);
    mask.scanLine(4)[4] = 255;
    const QImage same = EdgeSharpener::thickenMask(mask, 1, 100);
    QVERIFY(!same.isNull());
    QCOMPARE(same.constScanLine(4)[4], uchar(255));

    const QImage wide = EdgeSharpener::thickenMask(mask, 3, 100);
    QCOMPARE(wide.constScanLine(4)[4], uchar(255));
    QCOMPARE(wide.constScanLine(3)[4], uchar(255));
    QCOMPARE(wide.constScanLine(5)[4], uchar(255));
    QCOMPARE(wide.constScanLine(4)[3], uchar(255));
    QCOMPARE(wide.constScanLine(4)[5], uchar(255));
}

QTEST_MAIN(ThickenMaskTests)
#include "tst_thicken_mask.moc"
