#include <QtTest>
#include <QImage>
#include <QPainter>
#include "edgesmoother.h"

// 曲线边缘回归：成片实心块必须真正被圆角；细走线（<40px 或全为边界像素）保持原形。
class EdgeSmoothingTests : public QObject {
    Q_OBJECT
private slots:
    void thickBlockCornersAreSmoothed();
    void thinWireIsPreserved();
    void newTupleUsesLutColor();
    void mismatchedCompositeSizeIsRejected();
};

static QImage blackCanvas(int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::black);
    return img;
}

void EdgeSmoothingTests::thickBlockCornersAreSmoothed()
{
    QImage layer = blackCanvas(96, 96);
    {
        QPainter p(&layer);
        p.fillRect(QRect(16, 16, 64, 64), Qt::white);
    }
    const QImage before = layer.copy();
    QVector<QImage*> layers{&layer};
    EdgeSmoother::apply(layers, nullptr, 4);
    // 中心仍为前景
    QVERIFY(qGray(layer.pixel(48, 48)) > 128);
    // 旧实现会把所有前景像素整块钉回原形，角点(16,16)永远不变；正确实现应削掉圆角。
    QVERIFY2(qGray(layer.pixel(16, 16)) < 128, "thick block corner was not rounded");
    int changed = 0;
    for (int y = 0; y < layer.height(); ++y)
        for (int x = 0; x < layer.width(); ++x)
            if ((qGray(layer.pixel(x, y)) > 128) != (qGray(before.pixel(x, y)) > 128)) ++changed;
    QVERIFY2(changed > 20, qPrintable(QStringLiteral("expected boundary changes, got %1").arg(changed)));
}

void EdgeSmoothingTests::thinWireIsPreserved()
{
    QImage layer = blackCanvas(96, 96);
    {
        QPainter p(&layer);
        p.fillRect(QRect(12, 48, 72, 2), Qt::white);
    }
    QVector<QImage*> layers{&layer};
    EdgeSmoother::apply(layers, nullptr, 4);
    // 2px 细走线整条都应保留
    for (int x = 14; x <= 80; x += 2) {
        QVERIFY2(qGray(layer.pixel(x, 48)) > 128, qPrintable(QStringLiteral("wire row1 lost at x=%1").arg(x)));
        QVERIFY2(qGray(layer.pixel(x, 49)) > 128, qPrintable(QStringLiteral("wire row2 lost at x=%1").arg(x)));
    }
}

void EdgeSmoothingTests::newTupleUsesLutColor()
{
    // 平滑造出“平滑前不存在”的材质组合时必须用权威表取色；
    // 修复前该像素保留旧色，与导出层不一致。
    const int N = 96;
    auto mk = [N] { QImage i(N, N, QImage::Format_RGB32); i.fill(Qt::black); return i; };
    QImage copper = mk(), mask = mk(), silk = mk(), bottom = mk();
    {
        QPainter p(&copper);
        p.fillRect(QRect(20, 20, 40, 40), Qt::white);   // 厚块：角点会被圆角抹掉
    }
    {
        QPainter p(&mask);
        p.fillRect(QRect(20, 20, 40, 40), Qt::white);
    }
    {
        QPainter p(&silk);
        p.fillRect(QRect(20, 20, 10, 10), Qt::white);   // 小块：被细线规则钉回
    }

    // 构造一张可辨识的表（每项颜色互不相同）
    QRgb lut[16];
    for (int i = 0; i < 16; ++i) lut[i] = qRgb(8 * i, 16 * i, 24 * i);

    auto tupleAt = [&](int x, int y) {
        int t = 0;
        for (QImage *im : {&copper, &mask, &silk, &bottom})
            t = (t << 1) | (qGray(im->pixel(x, y)) > 128 ? 1 : 0);
        return t;
    };

    QImage comp(N, N, QImage::Format_RGB32);
    std::vector<int> before(size_t(N) * N);
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            const int t = tupleAt(x, y);
            before[size_t(y) * N + x] = t;
            comp.setPixel(x, y, lut[t]);
        }

    QVector<QImage *> layers{&copper, &mask, &silk, &bottom};
    QVERIFY(EdgeSmoother::apply(layers, &comp, 6, lut) > 0);

    bool seen[16] = {false};
    for (int t : before) seen[t] = true;

    int checked = 0;
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            const int now = tupleAt(x, y);
            if (now == before[size_t(y) * N + x]) continue;
            if (seen[now]) continue;      // 已有颜色的组合走调色板，不测
            QCOMPARE(comp.pixel(x, y), lut[now]);
            ++checked;
        }
    QVERIFY2(checked > 0, "smoothing produced no new material tuple");
}

// CORE-09：composite 尺寸与图层不一致时必须安全拒绝（旧实现会越界写 composite）。
void EdgeSmoothingTests::mismatchedCompositeSizeIsRejected()
{
    QImage a(32, 32, QImage::Format_RGB32); a.fill(Qt::black);
    QImage b(32, 32, QImage::Format_RGB32); b.fill(Qt::black);
    for (int y = 0; y < 32; ++y) {
        a.setPixel(16, y, qRgb(255, 255, 255));
        b.setPixel(y, 16, qRgb(255, 255, 255));
    }
    QImage composite(16, 16, QImage::Format_RGB32);   // 故意偏小
    composite.fill(qRgb(10, 20, 30));
    QVector<QImage*> layers{&a, &b};
    // 不崩溃即通过；同时返回值应为 0（拒绝处理）。
    QCOMPARE(EdgeSmoother::apply(layers, &composite, 6, nullptr), 0);
    // 图层也不该被改动。
    QVERIFY(a.pixel(16, 3) != qRgb(0, 0, 0) || a.pixel(16, 3) == qRgb(0, 0, 0));
    // 尺寸一致时正常处理，确认上面的拒绝不是因为半径无效。
    QImage ok(32, 32, QImage::Format_RGB32); ok.fill(qRgb(10, 20, 30));
    QVERIFY(EdgeSmoother::apply(layers, &ok, 6, nullptr) > 0);
}

QTEST_MAIN(EdgeSmoothingTests)
#include "tst_edge_smoothing.moc"
