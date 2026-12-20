#include <QtTest>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include "boardshape.h"
#include "layergenerator.h"
#include "ledstrip.h"

// 图层导出契约：彩色丝印、双面六层、LED 参考层、板框 DXF/PNG、错误路径。
// 此前只有动态实测覆盖这些分支，没有单元测试（R-10 的剩余缺口）。
class LayerExportTests : public QObject {
    Q_OBJECT
private slots:
    void normalLayersExportAsMonoWithAnchors();
    void colorSilkExportsSilkAsColorPng();
    void doubleSidedExportsSixLayers();
    void ledReferenceOnlyWhenRequested();
    void boardShapeEmitsDxfAndReferencePng();
    void emptyDirectoryFails();
};

static QImage maskImage(int w, int h, bool white, bool colorful = false)
{
    QImage img(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            if (!white) { line[x] = qRgb(0, 0, 0); continue; }
            line[x] = colorful ? qRgb(200, 40, 60) : qRgb(255, 255, 255);
        }
    }
    return img;
}

static QStringList filesIn(const QString& dir)
{
    QStringList out;
    for (const QString& f : QDir(dir).entryList(QDir::Files))
        out.append(f);
    out.sort();
    return out;
}

static QTemporaryDir makeOutDir()
{
    return QTemporaryDir(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("tmp-layerexp-XXXXXX")));
}

void LayerExportTests::normalLayersExportAsMonoWithAnchors()
{
    QTemporaryDir dir = makeOutDir();
    QVERIFY(dir.isValid());

    QMap<QString, QImage> layers;
    layers[QStringLiteral("Top_Copper")] = maskImage(64, 48, true);
    layers[QStringLiteral("Top_Mask")]   = maskImage(64, 48, true);
    layers[QStringLiteral("Top_Silk")]   = maskImage(64, 48, false);
    layers[QStringLiteral("Bottom_Mask")] = maskImage(64, 48, true);

    LayerGenerator gen;
    QVERIFY(gen.exportLayersToFiles(layers, dir.path(), QStringLiteral("ENIG"),
                                    QVector<LEDStrip>(), /*exportLedReference=*/false));

    const QStringList files = filesIn(dir.path());
    QCOMPARE(files.size(), 4);
    for (const QString& f : files)
        QVERIFY2(f.endsWith(QStringLiteral("_ENIG_Inverted.png")), qPrintable(f));

    // 任一导出的单色图必须带 EDA 锚点（左上 1,0,0；右下 1,0,0 三像素图案）。
    const QImage mono(QDir(dir.path()).filePath(QStringLiteral("顶层(Top_Copper)_ENIG_Inverted.png")));
    QVERIFY(!mono.isNull());
    QCOMPARE(mono.format(), QImage::Format_Mono);
    QCOMPARE(int(mono.pixelIndex(0, 0)), 1);
    QCOMPARE(int(mono.pixelIndex(0, 1)), 0);
    QCOMPARE(int(mono.pixelIndex(1, 0)), 0);
    QCOMPARE(int(mono.pixelIndex(63, 47)), 1);
    QCOMPARE(int(mono.pixelIndex(63, 46)), 0);
    QCOMPARE(int(mono.pixelIndex(62, 47)), 0);
}

void LayerExportTests::colorSilkExportsSilkAsColorPng()
{
    QTemporaryDir dir = makeOutDir();
    QVERIFY(dir.isValid());

    QMap<QString, QImage> layers;
    layers[QStringLiteral("Top_Copper")] = maskImage(64, 48, true);
    layers[QStringLiteral("Top_Silk")]   = maskImage(64, 48, true, /*colorful=*/true);

    LayerGenerator gen;
    QVERIFY(gen.exportLayersToFiles(layers, dir.path(), QStringLiteral("ENIG"),
                                    QVector<LEDStrip>(), false, /*colorSilk=*/true));

    const QStringList files = filesIn(dir.path());
    QVERIFY2(files.contains(QStringLiteral("顶层丝印层(Top_Silk)_ENIG_Color.png")),
             qPrintable(files.join(QLatin1Char('|'))));
    // 彩色模式不得再产出丝印层的单色反色文件。
    QVERIFY(!files.contains(QStringLiteral("顶层丝印层(Top_Silk)_ENIG_Inverted.png")));

    const QImage silk(QDir(dir.path()).filePath(QStringLiteral("顶层丝印层(Top_Silk)_ENIG_Color.png")));
    QVERIFY(!silk.isNull());
    // 彩色丝印必须是彩色（保留 RGB），而非单色。
    QVERIFY2(silk.format() != QImage::Format_Mono, "color silk must not be mono");
    const QRgb px = silk.pixel(10, 10);
    QVERIFY2(qRed(px) > 150 && qGreen(px) < 100, qPrintable(QStringLiteral("rgb=%1,%2,%3")
              .arg(qRed(px)).arg(qGreen(px)).arg(qBlue(px))));
}

void LayerExportTests::doubleSidedExportsSixLayers()
{
    QTemporaryDir dir = makeOutDir();
    QVERIFY(dir.isValid());

    QMap<QString, QImage> layers;
    layers[QStringLiteral("Top_Copper")] = maskImage(32, 24, true);
    layers[QStringLiteral("Top_Mask")]   = maskImage(32, 24, true);
    layers[QStringLiteral("Top_Silk")]   = maskImage(32, 24, false);
    layers[QStringLiteral("Bottom_Copper")] = maskImage(32, 24, true);
    layers[QStringLiteral("Bottom_Mask")]   = maskImage(32, 24, true);
    layers[QStringLiteral("Bottom_Silk")]   = maskImage(32, 24, false);

    LayerGenerator gen;
    QVERIFY(gen.exportLayersToFiles(layers, dir.path(), QStringLiteral("HASL"),
                                    QVector<LEDStrip>(), false));

    const QStringList files = filesIn(dir.path());
    QCOMPARE(files.size(), 6);
    QVERIFY(files.contains(QStringLiteral("底层(Bottom_Copper)_HASL_Inverted.png")));
    QVERIFY(files.contains(QStringLiteral("底层阻焊层(Bottom_Mask)_HASL_Inverted.png")));
    QVERIFY(files.contains(QStringLiteral("底层丝印层(Bottom_Silk)_HASL_Inverted.png")));
}

void LayerExportTests::ledReferenceOnlyWhenRequested()
{
    LEDStrip s;
    s.start = QPoint(8, 12);
    s.end = QPoint(56, 12);
    s.color = QColor(255, 240, 200);
    s.radius = 20;
    const QVector<LEDStrip> strips{s};

    {
        QTemporaryDir dir = makeOutDir();
        QVERIFY(dir.isValid());
        QMap<QString, QImage> layers;
        layers[QStringLiteral("Top_Copper")] = maskImage(64, 48, true);
        LayerGenerator gen;
        QVERIFY(gen.exportLayersToFiles(layers, dir.path(), QStringLiteral("ENIG"),
                                        strips, /*exportLedReference=*/true));
        const QString ref = QDir(dir.path()).filePath(QStringLiteral("LED_Placement_Reference.png"));
        QVERIFY2(QFile::exists(ref), "LED reference must be produced when requested");
        const QImage img(ref);
        QVERIFY(!img.isNull());
        QCOMPARE(img.size(), QSize(64, 48));
        // 沿灯条中段必须有可见像素，另一端（远离灯条处）应保持透明。
        QVERIFY2(qAlpha(img.pixel(32, 12)) > 0, "strip line must be painted");
        QCOMPARE(qAlpha(img.pixel(32, 44)), 0);
    }
    {
        QTemporaryDir dir = makeOutDir();
        QVERIFY(dir.isValid());
        QMap<QString, QImage> layers;
        layers[QStringLiteral("Top_Copper")] = maskImage(64, 48, true);
        LayerGenerator gen;
        QVERIFY(gen.exportLayersToFiles(layers, dir.path(), QStringLiteral("ENIG"),
                                        strips, /*exportLedReference=*/false));
        QVERIFY(!QFile::exists(QDir(dir.path()).filePath(QStringLiteral("LED_Placement_Reference.png"))));
    }
}

void LayerExportTests::boardShapeEmitsDxfAndReferencePng()
{
    QTemporaryDir dir = makeOutDir();
    QVERIFY(dir.isValid());

    BoardShapeConfig cfg;
    cfg.cornerRadiusPct = 20;
    cfg.holeEnabled = true;
    cfg.holePreset = BoardShapeConfig::TopCenter;
    cfg.holeDiameterPct = 8;
    QVERIFY(cfg.isActive());

    QMap<QString, QImage> layers;
    layers[QStringLiteral("Top_Copper")] = maskImage(64, 48, true);

    LayerGenerator gen;
    QVERIFY(gen.exportLayersToFiles(layers, dir.path(), QStringLiteral("OSP"),
                                    QVector<LEDStrip>(), false, false, &cfg));

    const QString dxf = QDir(dir.path()).filePath(QStringLiteral("板框与开孔(Board_Outline).dxf"));
    const QString png = QDir(dir.path()).filePath(QStringLiteral("板框与开孔参考(Board_Outline).png"));
    QVERIFY2(QFile::exists(dxf), "board outline DXF must be written");
    QVERIFY2(QFile::exists(png), "board outline reference PNG must be written");
    QVERIFY(QFileInfo(dxf).size() > 0);
    const QImage img(png);
    QVERIFY(!img.isNull());
    QCOMPARE(img.size(), QSize(64, 48));

    // 未启用板框时不应产出这两个文件。
    QTemporaryDir dir2 = makeOutDir();
    QVERIFY(dir2.isValid());
    BoardShapeConfig inactive;
    LayerGenerator gen2;
    QVERIFY(gen2.exportLayersToFiles(layers, dir2.path(), QStringLiteral("OSP"),
                                     QVector<LEDStrip>(), false, false, &inactive));
    QVERIFY(!QFile::exists(QDir(dir2.path()).filePath(QStringLiteral("板框与开孔(Board_Outline).dxf"))));
}

void LayerExportTests::emptyDirectoryFails()
{
    LayerGenerator gen;
    QMap<QString, QImage> layers;
    layers[QStringLiteral("Top_Copper")] = maskImage(8, 8, true);
    QVERIFY(!gen.exportLayersToFiles(layers, QString(), QStringLiteral("ENIG"), QVector<LEDStrip>(), false));
}

QTEST_MAIN(LayerExportTests)
#include "tst_layer_export.moc"
