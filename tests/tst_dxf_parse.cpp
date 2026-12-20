#include <QtTest>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QTextStream>
#include <QVector>
#include <algorithm>
#include <random>
#include "boardshape.h"

// F14 回归：DXF 松散线段拼接改为端点网格哈希索引后仍需正确成环；
// 同时验证超大文件被明确拒绝（原实现无任何上限）。
class DxfParseTests : public QObject {
    Q_OBJECT
private slots:
    void closedPolylineParses();
    void shuffledLooseLineSegmentsStillStitch();
    void oversizedFileIsRejected();
    void excessiveEntityPairsAreRejected();
    void negativeCoordinatesStillStitch();
};

static QString tmpDir()
{
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("tmp-dxf-parse"));
}

static void writeLineEntity(QTextStream &s, double x1, double y1, double x2, double y2)
{
    s << "0\nLINE\n8\n0\n";
    s << "10\n" << x1 << "\n20\n" << y1 << "\n";
    s << "11\n" << x2 << "\n21\n" << y2 << "\n";
}

void DxfParseTests::closedPolylineParses()
{
    QDir().mkpath(tmpDir());
    const QString path = QDir(tmpDir()).filePath(QStringLiteral("poly.dxf"));
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    QTextStream s(&f);
    s << "0\nSECTION\n2\nENTITIES\n";
    s << "0\nLWPOLYLINE\n8\n0\n90\n4\n70\n1\n";
    s << "10\n0\n20\n0\n10\n100\n20\n0\n10\n100\n20\n50\n10\n0\n20\n50\n";
    s << "0\nENDSEC\n0\nEOF\n";
    f.close();

    const BoardShape::DxfOutlineResult r = BoardShape::parseDxfOutline(path);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(r.outlineNorm.size() >= 3);
}

void DxfParseTests::shuffledLooseLineSegmentsStillStitch()
{
    QDir().mkpath(tmpDir());
    const QString path = QDir(tmpDir()).filePath(QStringLiteral("loose.dxf"));

    // 一个 100×100 的方形，每边切成 N/4 段，打乱顺序写成独立 LINE。
    const int N = 4000;
    const int perSide = N / 4;
    QVector<QPair<QPointF, QPointF>> segs;
    segs.reserve(N);
    auto pt = [&](int i) -> QPointF {
        const int side = (i / perSide) % 4;
        const double t = double(i % perSide) / double(perSide);
        if (side == 0) return QPointF(100.0 * t, 0.0);
        if (side == 1) return QPointF(100.0, 100.0 * t);
        if (side == 2) return QPointF(100.0 * (1.0 - t), 100.0);
        return QPointF(0.0, 100.0 * (1.0 - t));
    };
    for (int i = 0; i < N; ++i) {
        segs.append({pt(i), pt((i + 1) % N)});
    }
    std::mt19937 rng(20261219u);
    std::shuffle(segs.begin(), segs.end(), rng);

    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    QTextStream s(&f);
    s << "0\nSECTION\n2\nENTITIES\n";
    for (const auto &seg : segs)
        writeLineEntity(s, seg.first.x(), seg.first.y(), seg.second.x(), seg.second.y());
    s << "0\nENDSEC\n0\nEOF\n";
    f.close();

    QElapsedTimer timer;
    timer.start();
    const BoardShape::DxfOutlineResult r = BoardShape::parseDxfOutline(path);
    const qint64 ms = timer.elapsed();
    qInfo() << "loose segments" << N << "parse ms" << ms;
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(r.outlineNorm.size() >= 4);
    QVERIFY2(ms < 15000, qPrintable(QStringLiteral("parse took %1 ms").arg(ms)));
}

void DxfParseTests::oversizedFileIsRejected()
{
    QDir().mkpath(tmpDir());
    const QString path = QDir(tmpDir()).filePath(QStringLiteral("huge.dxf"));
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    // 稀疏文件：逻辑大小超过 64 MB 上限，不实际写满磁盘。
    QVERIFY(f.seek(64LL * 1024 * 1024 + 16));
    QVERIFY(f.write("0") == 1);
    f.close();
    QVERIFY(QFileInfo(path).size() > 64LL * 1024 * 1024);

    const BoardShape::DxfOutlineResult r = BoardShape::parseDxfOutline(path);
    QVERIFY(!r.ok);
    QVERIFY(r.error.contains(QStringLiteral("过大")));
    QFile::remove(path);
}

void DxfParseTests::excessiveEntityPairsAreRejected()
{
    // F14 上限分支：组数超过 2,000,000 时必须在解析阶段拒绝，不能继续吃内存。
    // 每对写两行，控制在 ~2,000,004 组，文件约 16 MB（低于 64 MB 文件上限，只触发组数上限）。
    QDir().mkpath(tmpDir());
    const QString path = QDir(tmpDir()).filePath(QStringLiteral("toomany.dxf"));
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    {
        QTextStream s(&f);
        const int kPairs = 2000004;
        s << "0\nSECTION\n2\nENTITIES\n";
        for (int i = 0; i < kPairs; ++i) s << "0\nLINE\n";
        s << "0\nENDSEC\n0\nEOF\n";
    }
    f.close();
    QVERIFY(QFileInfo(path).size() <= 64LL * 1024 * 1024);

    const BoardShape::DxfOutlineResult r = BoardShape::parseDxfOutline(path);
    QVERIFY2(!r.ok, "entity pair limit was not enforced");
    QVERIFY2(r.error.contains(QStringLiteral("过多")), qPrintable(r.error));
    QFile::remove(path);
}

void DxfParseTests::negativeCoordinatesStillStitch()
{
    // 端点索引 key 曾对负坐标做有符号左移（C++17 未定义行为）；DXF 原点在中心时负数坐标常见。
    QDir().mkpath(tmpDir());
    const QString path = QDir(tmpDir()).filePath(QStringLiteral("negative.dxf"));
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    {
        QTextStream s(&f);
        s << "0\nSECTION\n2\nENTITIES\n";
        // 以 (-50,-50) 为左下角、边长 100 的方形，切成 4 段并打乱顺序。
        const QVector<QPair<QPair<double,double>, QPair<double,double>>> segs{
            {{-50.0,-50.0},{ 50.0,-50.0}},
            {{ 50.0,-50.0},{ 50.0, 50.0}},
            {{ 50.0, 50.0},{-50.0, 50.0}},
            {{-50.0, 50.0},{-50.0,-50.0}}};
        const int order[4] = {2, 0, 3, 1};
        for (int k = 0; k < 4; ++k) {
            const auto& sg = segs[order[k]];
            writeLineEntity(s, sg.first.first, sg.first.second, sg.second.first, sg.second.second);
        }
        s << "0\nENDSEC\n0\nEOF\n";
    }
    f.close();

    const BoardShape::DxfOutlineResult r = BoardShape::parseDxfOutline(path);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(r.outlineNorm.size() >= 4);
    // 归一化后应覆盖整个 0..1 范围（负坐标被正确映射，没有被截断或丢弃）。
    double minX = 2.0, maxX = -1.0, minY = 2.0, maxY = -1.0;
    for (const QPointF& p : r.outlineNorm) {
        minX = qMin(minX, p.x()); maxX = qMax(maxX, p.x());
        minY = qMin(minY, p.y()); maxY = qMax(maxY, p.y());
    }
    QVERIFY(minX < 0.01);
    QVERIFY(maxX > 0.99);
    QVERIFY(minY < 0.01);
    QVERIFY(maxY > 0.99);
    QFile::remove(path);
}

QTEST_MAIN(DxfParseTests)
#include "tst_dxf_parse.moc"
