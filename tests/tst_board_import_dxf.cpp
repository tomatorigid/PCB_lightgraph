#include <QtTest>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QRadioButton>
#include <QTemporaryDir>
#include <QTextStream>
#include "boardimportdialog.h"

// DXF / SVG 矢量板框导入的对话框级契约。
// 注意：Result 只在用户点「确定导入」后填充（需真实图片通过覆盖检查），
// 因此这里检查矢量轮廓载入后立即可观察的控件状态：宽高输入框与「DXF / SVG 边缘」单选按钮。
class BoardImportDxfTests : public QObject {
    Q_OBJECT
private slots:
    void validDxfSwitchesToDxfShape();
    void invalidDxfReportsError();
    void dxfDimensionsPreserveAspect();
    void extremeDxfDimensionsKeepAspect();
    void svgOutlineLoadsAndPreservesAspect();
};

static QTemporaryDir makeDir()
{
    return QTemporaryDir(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("tmp-dxfdlg-XXXXXX")));
}

static QString writeRectDxf(const QString& dirPath, double w, double h)
{
    const QString path = QDir(dirPath).filePath(QStringLiteral("rect.dxf"));
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return QString();
    QTextStream s(&f);
    s << "0\nSECTION\n2\nHEADER\n9\n$INSUNITS\n70\n4\n0\nENDSEC\n";   // 4 = mm
    s << "0\nSECTION\n2\nENTITIES\n";
    s << "0\nLWPOLYLINE\n8\n0\n90\n4\n70\n1\n";
    s << "10\n0\n20\n0\n";
    s << "10\n" << w << "\n20\n0\n";
    s << "10\n" << w << "\n20\n" << h << "\n";
    s << "10\n0\n20\n" << h << "\n";
    s << "0\nENDSEC\n0\nEOF\n";
    return path;
}

static QString writeRectSvg(const QString& dirPath, double wMm, double hMm)
{
    const QString path = QDir(dirPath).filePath(QStringLiteral("rect.svg"));
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return QString();
    QTextStream s(&f);
    s << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << wMm << "mm\" height=\"" << hMm
      << "mm\" viewBox=\"0 0 " << wMm << " " << hMm << "\">\n"
      << "  <rect x=\"0\" y=\"0\" width=\"" << wMm << "\" height=\"" << hMm << "\" fill=\"#000000\"/>\n"
      << "</svg>\n";
    return path;
}

// 对话框里只有宽/高两个 QDoubleSpinBox 的区间是 5..2000（其余为不同区间）。
static QVector<QDoubleSpinBox*> dimensionSpins(BoardImportDialog& dlg)
{
    QVector<QDoubleSpinBox*> out;
    for (QDoubleSpinBox* sb : dlg.findChildren<QDoubleSpinBox*>()) {
        if (qFuzzyCompare(sb->minimum(), 5.0) && qFuzzyCompare(sb->maximum(), 2000.0))
            out.append(sb);
    }
    return out;
}

static bool dxfRadioChecked(BoardImportDialog& dlg)
{
    for (QRadioButton* rb : dlg.findChildren<QRadioButton*>()) {
        if (rb->isChecked() && rb->text().contains(QStringLiteral("DXF"), Qt::CaseInsensitive))
            return true;
    }
    return false;
}

void BoardImportDxfTests::validDxfSwitchesToDxfShape()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    const QString dxf = writeRectDxf(dir.path(), 60.0, 40.0);
    QVERIFY(!dxf.isEmpty());

    BoardImportDialog::InitialState init;
    BoardImportDialog dlg(init, nullptr);
    QString err;
    QVERIFY2(dlg.loadDxfOutlinePath(dxf, &err), qPrintable(err));

    // 载入成功后应切到「DXF 轮廓」形状，并且宽高被填成等比尺寸（3:2）。
    QVERIFY2(dxfRadioChecked(dlg), "DXF radio should be selected after a successful load");
    const QVector<QDoubleSpinBox*> spins = dimensionSpins(dlg);
    QCOMPARE(spins.size(), 2);
    double w = spins[0]->value(), h = spins[1]->value();
    if (w < h) qSwap(w, h);
    QVERIFY(w > 0.0);
    QVERIFY(h > 0.0);
    QVERIFY2(qAbs(w / h - 1.5) < 0.05, qPrintable(QStringLiteral("aspect=%1").arg(w / h)));
}

void BoardImportDxfTests::invalidDxfReportsError()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    const QString bad = QDir(dir.path()).filePath(QStringLiteral("broken.dxf"));
    QFile f(bad);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    QTextStream(&f) << "this is not a dxf\n";
    f.close();

    BoardImportDialog::InitialState init;
    BoardImportDialog dlg(init, nullptr);
    QString err;
    QVERIFY2(!dlg.loadDxfOutlinePath(bad, &err), "broken dxf must be rejected");
    QVERIFY2(!err.isEmpty(), "error message must be provided");
    QVERIFY2(!dxfRadioChecked(dlg), "failed load must not switch to DXF shape");

    QString err2;
    QVERIFY(!dlg.loadDxfOutlinePath(QDir(dir.path()).filePath(QStringLiteral("nope.dxf")), &err2));
    QVERIFY(!err2.isEmpty());
}

void BoardImportDxfTests::dxfDimensionsPreserveAspect()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    // 3:1 细长板框：导入后宽高必须保持 3:1，不得被独立夹取破坏比例。
    const QString dxf = writeRectDxf(dir.path(), 90.0, 30.0);
    QVERIFY(!dxf.isEmpty());

    BoardImportDialog::InitialState init;
    BoardImportDialog dlg(init, nullptr);
    QString err;
    QVERIFY2(dlg.loadDxfOutlinePath(dxf, &err), qPrintable(err));

    const QVector<QDoubleSpinBox*> spins = dimensionSpins(dlg);
    QCOMPARE(spins.size(), 2);
    double w = spins[0]->value(), h = spins[1]->value();
    if (w < h) qSwap(w, h);
    QVERIFY2(qAbs(w / h - 3.0) < 0.05, qPrintable(QStringLiteral("aspect=%1").arg(w / h)));
}

void BoardImportDxfTests::extremeDxfDimensionsKeepAspect()
{
    // 原始尺寸超出 [5,500] mm 时，旧实现分别钳制宽高会把板形拉坏。
    struct Case { double w; double h; };
    const QVector<Case> cases{ {600.0, 20.0}, {20.0, 600.0}, {1200.0, 8.0} };
    for (const Case& c : cases) {
        QTemporaryDir dir = makeDir();
        QVERIFY(dir.isValid());
        const QString dxf = writeRectDxf(dir.path(), c.w, c.h);
        QVERIFY(!dxf.isEmpty());

        BoardImportDialog::InitialState init;
        BoardImportDialog dlg(init, nullptr);
        QString err;
        QVERIFY2(dlg.loadDxfOutlinePath(dxf, &err), qPrintable(err));
        const QVector<QDoubleSpinBox*> spins = dimensionSpins(dlg);
        QCOMPARE(spins.size(), 2);
        double w = spins[0]->value(), h = spins[1]->value();
        const double want = c.w / c.h;
        const double got = w / h;
        QVERIFY2(qAbs(got - want) / want < 0.01,
                 qPrintable(QStringLiteral("source %1×%2 mm: got %3×%4 mm, aspect %5 want %6")
                                .arg(c.w).arg(c.h).arg(w).arg(h).arg(got).arg(want)));
        QVERIFY(w >= 5.0 && w <= 2000.0 && h >= 5.0 && h <= 2000.0);
    }
}

void BoardImportDxfTests::svgOutlineLoadsAndPreservesAspect()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    const QString svg = writeRectSvg(dir.path(), 90.0, 30.0);
    QVERIFY(!svg.isEmpty());

    BoardImportDialog::InitialState init;
    BoardImportDialog dlg(init, nullptr);
    QString err;
    QVERIFY2(dlg.loadDxfOutlinePath(svg, &err), qPrintable(err));
    QVERIFY2(dxfRadioChecked(dlg), "DXF / SVG outline radio should be selected after SVG load");
    const QVector<QDoubleSpinBox*> spins = dimensionSpins(dlg);
    QCOMPARE(spins.size(), 2);
    double w = spins[0]->value(), h = spins[1]->value();
    if (w < h) qSwap(w, h);
    QVERIFY2(qAbs(w / h - 3.0) < 0.08, qPrintable(QStringLiteral("SVG aspect=%1").arg(w / h)));
    QVERIFY2(qAbs(w - 90.0) < 2.0, qPrintable(QStringLiteral("SVG long edge=%1 mm").arg(w)));
}

QTEST_MAIN(BoardImportDxfTests)
#include "tst_board_import_dxf.moc"
