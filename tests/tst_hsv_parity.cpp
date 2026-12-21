#include <QtTest>
#include <QColor>
#include <cmath>
#include <algorithm>

// CPU(QColor)/GPU(GLSL 整数 HSV) 判定一致性：GPU 的色相必须与 QColor::hue() 完全一致，
// 否则同一图片在“仅CPU”与“强制GPU”下会导出不同的金属/丝印分布（实测曾差 0.26% 的颜色）。
class HsvParityTests : public QObject {
    Q_OBJECT
private slots:
    void gpuHueMatchesQColorOnSample();
    void hueDistanceHandlesWraparound();
    void hueDistanceRejectsInvalidHue();
};

// 与 gpurenderbackend.cpp 中 rgbToHsv 的实现保持同一算法（含百分之一度截断）。
static int gpuHue(int r, int g, int b)
{
    const int maxv = std::max(r, std::max(g, b));
    const int minv = std::min(r, std::min(g, b));
    if (maxv == 0) return -1;
    if (maxv == minv) return -1;
    const double delta = double(maxv - minv);
    double hue;
    if (maxv == r) hue = 60.0 * double(g - b) / delta;
    else if (maxv == g) hue = 60.0 * double(b - r) / delta + 120.0;
    else hue = 60.0 * double(r - g) / delta + 240.0;
    if (hue < 0.0) hue += 360.0;
    return int(std::round(hue * 100.0)) / 100;
}

void HsvParityTests::gpuHueMatchesQColorOnSample()
{
    int checked = 0;
    int mismatched = 0;
    for (int r = 0; r < 256; r += 13)
        for (int g = 0; g < 256; g += 13)
            for (int b = 0; b < 256; b += 13) {
                const QColor c(r, g, b);
                const int real = c.hue();
                const int approx = gpuHue(r, g, b);
                ++checked;
                if (real != approx) ++mismatched;
            }
    QVERIFY(checked > 5000);
    // 用 round(hue) 而非 round(hue*100)/100 时，约 46% 的颜色会不一致。
    QVERIFY2(mismatched == 0,
             qPrintable(QStringLiteral("gpu hue mismatch on %1 of %2 colors").arg(mismatched).arg(checked)));
}

void HsvParityTests::hueDistanceHandlesWraparound()
{
    auto dist = [](int a, int b) {
        if (a < 0 || b < 0) return 360;
        const int d = std::abs(a - b) % 360;
        return d > 180 ? 360 - d : d;
    };
    QCOMPARE(dist(355, 5), 10);      // 跨越 0/360 接缝
    QCOMPARE(dist(5, 355), 10);
    QCOMPARE(dist(0, 359), 1);
    QCOMPARE(dist(0, 45), 45);
    QCOMPARE(dist(180, 0), 180);
}

void HsvParityTests::hueDistanceRejectsInvalidHue()
{
    // OSP 自定义色为灰/黑时 hue() 返回 -1：必须视为不匹配，不能因 abs(-1-15)=16<25 被误判为金属。
    auto dist = [](int a, int b) {
        if (a < 0 || b < 0) return 360;
        const int d = std::abs(a - b) % 360;
        return d > 180 ? 360 - d : d;
    };
    QVERIFY(dist(-1, 15) >= 25);
    QVERIFY(dist(15, -1) >= 25);
    QVERIFY(dist(-1, -1) >= 25);
}

QTEST_MAIN(HsvParityTests)
#include "tst_hsv_parity.moc"
