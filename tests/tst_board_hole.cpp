#include <QtTest>
#include <QFile>
#include <QDir>
#include <QTemporaryDir>
#include "boardshape.h"

// F03 回归：异形板框下孔越界时，几何解析必须禁用孔，DXF 不得再输出 CIRCLE；合法孔位保持可用。
class BoardHoleTests : public QObject {
    Q_OBJECT
private slots:
    void holeOutsideCustomOutlineIsDisabled();
    void holeInsideCustomOutlineRemainsEnabled();
};

static BoardShapeConfig leftHalfOutline()
{
    BoardShapeConfig cfg;
    cfg.customOutlineNorm = { QPointF(0.0, 0.0), QPointF(0.5, 0.0),
                              QPointF(0.5, 1.0), QPointF(0.0, 1.0) };
    cfg.holeEnabled = true;
    cfg.holePreset = BoardShapeConfig::Custom;
    cfg.holePosXPct = 50;
    cfg.holePosYPct = 50;
    cfg.holeDiameterPct = 10;
    cfg.holeMetalRing = true;
    cfg.holeRingWidthPct = 2;
    return cfg;
}

void BoardHoleTests::holeOutsideCustomOutlineIsDisabled()
{
    const QSize size(400, 400);
    const BoardShapeConfig cfg = leftHalfOutline();
    const BoardShape::PixelGeometry g = BoardShape::resolvePixelGeometry(cfg, size, false);
    // 孔心在 x=50% 恰位于多边形边界上，整个孔不可能完全在板内。
    QVERIFY(!g.holeEnabled);

    // 本机默认 TEMP 目录对测试进程不可写，临时目录放在测试可执行文件旁。
    QTemporaryDir dir(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("tmp-board-hole-XXXXXX")));
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("outline.dxf"));
    QVERIFY(BoardShape::exportOutlineDxf(cfg, size, path, 100.0));
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray dxf = f.readAll();
    QVERIFY2(!dxf.contains("CIRCLE"), "invalid hole must not be exported as DXF CIRCLE");
}

void BoardHoleTests::holeInsideCustomOutlineRemainsEnabled()
{
    const QSize size(400, 400);
    BoardShapeConfig cfg;
    cfg.customOutlineNorm = { QPointF(0.0, 0.0), QPointF(1.0, 0.0),
                              QPointF(1.0, 1.0), QPointF(0.0, 1.0) };
    cfg.holeEnabled = true;
    cfg.holePreset = BoardShapeConfig::Custom;
    cfg.holePosXPct = 50;
    cfg.holePosYPct = 50;
    cfg.holeDiameterPct = 6;
    cfg.holeMetalRing = true;
    cfg.holeRingWidthPct = 2;
    const BoardShape::PixelGeometry g = BoardShape::resolvePixelGeometry(cfg, size, false);
    QVERIFY(g.holeEnabled);
    QVERIFY(g.holeRadius > 0.0);
    QVERIFY(g.ringOuterRadius > g.holeRadius);

    QTemporaryDir dir(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("tmp-board-hole-XXXXXX")));
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("outline.dxf"));
    QVERIFY(BoardShape::exportOutlineDxf(cfg, size, path, 100.0));
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QVERIFY(f.readAll().contains("CIRCLE"));
}

QTEST_MAIN(BoardHoleTests)
#include "tst_board_hole.moc"
