#include <QtTest>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QRadioButton>
#include <QTemporaryDir>
#include <QTextStream>
#include "boardimportdialog.h"

// DXF 板框导入的对话框级契约。
// 注意：Result 只在用户点「确定导入」后填充（需真实图片通过覆盖检查），
// 因此这里检查 DXF 载入后立即可观察的控件状态：宽高输入框与「DXF 轮廓」单选按钮。
class BoardImportDxfTests : public QObject {
    Q_OBJECT
private slots:
    void validDxfSwitchesToDxfShape();
    void invalidDxfReportsError();
    void dxfDimensionsPreserveAspect();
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

QTEST_MAIN(BoardImportDxfTests)
#include "tst_board_import_dxf.moc"
