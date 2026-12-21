#include <QtTest>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <QTemporaryDir>
#include "eprj3exporter.h"

// 覆盖 .eprj3 导出中此前无单测的两条几何分支：
// 1) 自定义（DXF）外轮廓写入 layerId=11 的多边形，坐标按归一化 → mil 映射；
// 2) 板框钥匙链孔在导出中生成 ROUND hole 与 ELLIPSE PAD。
class Eprj3GeometryTests : public QObject {
    Q_OBJECT
private slots:
    void customOutlineWritesPolygonPath();
    void holeExportsRoundHoleAndPad();
    void mismatchedAspectIsRejected();
    void interruptedExportRollsBackPcb();
    void completedExportLeavesNoJournal();
    void journalOnlyAfterBothCommittedIsCleanedUp();
    void journalWithUntouchedPcbNeedsNoRollback();
    void corruptedBackupIsNotRolledBack();
    void journalWriteFailureAbortsExport();
    void reexportHealsInterruptedStateFirst();
    void crashDuringRollbackRestoresFromBackup();
    void failedRollbackKeepsBackupAndJournal();
    void exportRefusesToStartWhenRecoveryFailed();
    void corruptJournalKeepsBackupAndJournal();
    void manifestFailureKeepsBackupWhenRestoreFails();
    void colorSilkEmitsObjAndBlobInsteadOfVectorSilk();
    void doubleSidedEmitsMirroredBottomLayers();
    void ledStripsWrittenToDocumentLayer13();
};

static QImage layerImage(int w, int h, bool filled)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(filled ? qRgb(255, 255, 255) : qRgb(0, 0, 0));
    return img;
}

static QTemporaryDir makeDir()
{
    // 本机默认 TEMP 对测试进程不可写，临时目录放在可执行文件旁。
    return QTemporaryDir(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("tmp-eprj3-XXXXXX")));
}

static QString epcb2Text(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QString();
    return QString::fromUtf8(f.readAll());
}

// 在 "path":[...] 段里取出数字序列，用于验证轮廓点是否被正确写入。
static QVector<double> firstPathNumbers(const QString& text)
{
    QVector<double> out;
    const int pathPos = text.indexOf(QStringLiteral("\"path\":["));
    if (pathPos < 0) return out;
    int i = pathPos + 8;
    while (i < text.size() && text.at(i) != QLatin1Char(']')) {
        if (text.at(i).isDigit() || text.at(i) == QLatin1Char('-')) {
            int j = i;
            while (j < text.size() && (text.at(j).isDigit() || text.at(j) == QLatin1Char('-') || text.at(j) == QLatin1Char('.'))) ++j;
            out.append(text.mid(i, j - i).toDouble());
            i = j;
        } else {
            ++i;
        }
        if (out.size() >= 8) break;
    }
    return out;
}

void Eprj3GeometryTests::customOutlineWritesPolygonPath()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());

    Eprj3ExportInput in;
    in.topCopper = layerImage(200, 100, true);
    in.topMask = layerImage(200, 100, true);
    in.topSilk = layerImage(200, 100, false);
    in.surfaceFinishKey = QStringLiteral("沉金 (金黄色)");
    in.maskColorKey = QStringLiteral("蓝色");
    in.sourceSize = QSize(200, 100);
    // 三角形自定义轮廓（归一化坐标，Y 轴向下）。
    in.boardShape.customOutlineNorm = {QPointF(0.0, 0.0), QPointF(1.0, 0.0), QPointF(0.5, 1.0)};

    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("outline");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;

    const Eprj3ExportResult r = Eprj3Exporter::exportProject(in, opt);
    QVERIFY2(r.ok, qPrintable(r.errorMessage));

    const QString text = epcb2Text(r.epcb2FilePath);
    QVERIFY(!text.isEmpty());
    QVERIFY2(text.contains(QStringLiteral("\"layerId\":11")), "board outline layer missing");
    // 自定义轮廓首点代码是 "L"（圆角矩形才是 "R"）。
    QVERIFY2(text.contains(QStringLiteral("\"L\"")), "custom outline should use line point code");
    const QVector<double> nums = firstPathNumbers(text);
    QVERIFY2(nums.size() >= 6, "outline path has too few coordinates");
    // 归一化 (0,0) → mil (0, heightMil)；100×50mm 板高度 = 50/25.4*1000 ≈ 1968.5 mil。
    QVERIFY(qAbs(nums.at(0)) < 0.01);
    QVERIFY(nums.at(1) > 1900.0 && nums.at(1) < 2050.0);
    // 第二点归一化 (1,0) → mil (widthMil, 同高)，宽度 = 100/25.4*1000 ≈ 3937 mil。
    QVERIFY(nums.at(2) > 3900.0 && nums.at(2) < 3970.0);
    QVERIFY(nums.at(3) > 1900.0 && nums.at(3) < 2050.0);
}

void Eprj3GeometryTests::holeExportsRoundHoleAndPad()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());

    Eprj3ExportInput in;
    in.topCopper = layerImage(200, 200, true);
    in.topMask = layerImage(200, 200, true);
    in.topSilk = layerImage(200, 200, false);
    in.surfaceFinishKey = QStringLiteral("沉金 (金黄色)");
    in.maskColorKey = QStringLiteral("蓝色");
    in.sourceSize = QSize(200, 200);
    in.boardShape.holeEnabled = true;
    in.boardShape.holePreset = BoardShapeConfig::TopCenter;
    in.boardShape.holePosXPct = 50;
    in.boardShape.holePosYPct = 8;
    in.boardShape.holeDiameterPct = 6;
    in.boardShape.holeMetalRing = true;
    in.boardShape.holeRingWidthPct = 2;

    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("hole");
    opt.widthMm = 100.0;
    opt.heightMm = 100.0;

    const Eprj3ExportResult r = Eprj3Exporter::exportProject(in, opt);
    QVERIFY2(r.ok, qPrintable(r.errorMessage));

    const QString text = epcb2Text(r.epcb2FilePath);
    QVERIFY2(text.contains(QStringLiteral("\"holeType\":\"ROUND\"")), "ROUND hole missing");
    QVERIFY2(text.contains(QStringLiteral("\"layerId\":12")), "pad layer missing");
    QVERIFY2(text.contains(QStringLiteral("\"padType\":\"ELLIPSE\"")), "ELLIPSE pad missing");
}

void Eprj3GeometryTests::mismatchedAspectIsRejected()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());

    Eprj3ExportInput in;
    in.topCopper = layerImage(200, 100, true);
    in.topMask = layerImage(200, 100, true);
    in.topSilk = layerImage(200, 100, false);
    in.surfaceFinishKey = QStringLiteral("沉金 (金黄色)");
    in.maskColorKey = QStringLiteral("蓝色");
    in.sourceSize = QSize(200, 100);   // 2:1

    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("mismatch");
    opt.widthMm = 100.0;
    opt.heightMm = 100.0;              // 1:1，应被拒绝

    const Eprj3ExportResult r = Eprj3Exporter::exportProject(in, opt);
    QVERIFY2(!r.ok, "mismatched aspect should be rejected");
    QVERIFY2(r.errorMessage.contains(QStringLiteral("宽高比")), qPrintable(r.errorMessage));

    // 等比尺寸应通过。
    opt.projectName = QStringLiteral("match");
    opt.heightMm = 50.0;
    const Eprj3ExportResult ok = Eprj3Exporter::exportProject(in, opt);
    QVERIFY2(ok.ok, qPrintable(ok.errorMessage));
}

static Eprj3ExportInput simpleInput(int w, int h)
{
    Eprj3ExportInput in;
    in.topCopper = layerImage(w, h, true);
    in.topMask = layerImage(w, h, true);
    in.topSilk = layerImage(w, h, false);
    in.surfaceFinishKey = QStringLiteral("沉金 (金黄色)");
    in.maskColorKey = QStringLiteral("蓝色");
    in.sourceSize = QSize(w, h);
    return in;
}

// F15 崩溃恢复：模拟「PCB 已写入、清单未提交、事务日志仍残留」的中断状态，
// 恢复函数必须把 PCB 回滚到上一版本（.prev），而不是留下新 PCB + 旧清单。
void Eprj3GeometryTests::interruptedExportRollsBackPcb()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());

    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("interrupted");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;

    // 先做一次正常导出，得到「旧 PCB + 旧清单」的一致工程。
    const Eprj3ExportResult first = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(first.ok, qPrintable(first.errorMessage));
    // 正常导出不应留下日志或备份。
    QVERIFY(!QFile::exists(QDir(first.projectDir).filePath(QStringLiteral(".eprj3-export.journal"))));
    QVERIFY(!QFile::exists(first.epcb2FilePath + QStringLiteral(".prev")));

    QFile oldPcb(first.epcb2FilePath);
    QVERIFY(oldPcb.open(QIODevice::ReadOnly));
    const QByteArray oldBytes = oldPcb.readAll();
    oldPcb.close();

    // 构造中断现场：把旧 PCB 存为 .prev，正式 PCB 换成"新内容"，清单保持旧的不动。
    QFile prev(first.epcb2FilePath + QStringLiteral(".prev"));
    QVERIFY(prev.open(QIODevice::WriteOnly));
    prev.write(oldBytes);
    prev.close();
    const QByteArray newBytes = QByteArray("NEW-PCB-CONTENT-") + oldBytes.left(64);
    QFile pcb(first.epcb2FilePath);
    QVERIFY(pcb.open(QIODevice::WriteOnly));
    pcb.write(newBytes);
    pcb.close();

    QJsonObject journal;
    journal[QStringLiteral("version")] = 2;
    journal[QStringLiteral("epcb2")] = QStringLiteral("PCB1.epcb2");
    journal[QStringLiteral("newPcbSha256")] =
        QString::fromLatin1(QCryptographicHash::hash(newBytes, QCryptographicHash::Sha256).toHex());
    journal[QStringLiteral("newManifestSha256")] = QStringLiteral("not-the-current-manifest");
    // 新版恢复要求「日志里记过旧 PCB 摘要」才允许回滚（防止 .prev 被截断或陈旧时毁掉工程）。
    journal[QStringLiteral("prevPcbSha256")] =
        QString::fromLatin1(QCryptographicHash::hash(oldBytes, QCryptographicHash::Sha256).toHex());
    QFile jf(QDir(first.projectDir).filePath(QStringLiteral(".eprj3-export.journal")));
    QVERIFY(jf.open(QIODevice::WriteOnly));
    jf.write(QJsonDocument(journal).toJson(QJsonDocument::Compact));
    jf.close();

    // 恢复：PCB 必须回到旧内容，日志与备份被清理。
    QString detail;
    const bool repaired = Eprj3Exporter::recoverInterruptedExport(first.projectDir, &detail);
    QVERIFY2(repaired, qPrintable(detail));

    QFile after(first.epcb2FilePath);
    QVERIFY(after.open(QIODevice::ReadOnly));
    QCOMPARE(after.readAll(), oldBytes);
    after.close();
    QVERIFY(!QFile::exists(QDir(first.projectDir).filePath(QStringLiteral(".eprj3-export.journal"))));
    QVERIFY(!QFile::exists(first.epcb2FilePath + QStringLiteral(".prev")));

    // 再次调用应无事可做。
    QVERIFY(!Eprj3Exporter::recoverInterruptedExport(first.projectDir, &detail));
}

// F15：正常导出后不得残留日志/备份，否则下次打开会被误判为"中断"。
void Eprj3GeometryTests::completedExportLeavesNoJournal()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("clean");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;
    const Eprj3ExportResult r = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(r.ok, qPrintable(r.errorMessage));
    QVERIFY(!QFile::exists(QDir(r.projectDir).filePath(QStringLiteral(".eprj3-export.journal"))));
    QVERIFY(!QFile::exists(r.epcb2FilePath + QStringLiteral(".prev")));
// 无日志时恢复函数应返回 false（没做事）。
    QString detail;
    QVERIFY(!Eprj3Exporter::recoverInterruptedExport(r.projectDir, &detail));
}

// F15 恢复分支②：清单与 PCB 都已提交、仅残留日志（进程在删除日志前被杀）。
// 此时绝不能回滚，只能收尾清理。
void Eprj3GeometryTests::journalOnlyAfterBothCommittedIsCleanedUp()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("committed");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;
    const Eprj3ExportResult r = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(r.ok, qPrintable(r.errorMessage));

    QFile pcbBefore(r.epcb2FilePath);
    QVERIFY(pcbBefore.open(QIODevice::ReadOnly));
    const QByteArray pcbBytes = pcbBefore.readAll();
    pcbBefore.close();
    const QString manifestPath = QDir(r.projectDir).filePath(QStringLiteral("committed.eprj3"));
    QFile manBefore(manifestPath);
    QVERIFY(manBefore.open(QIODevice::ReadOnly));
    const QByteArray manBytes = manBefore.readAll();
    manBefore.close();

    // 日志里写的就是磁盘上现有清单/PCB 的摘要 ⇒ 代表「已完成、只差清理」。
    QJsonObject journal;
    journal[QStringLiteral("version")] = 2;
    journal[QStringLiteral("epcb2")] = QStringLiteral("PCB1.epcb2");
    journal[QStringLiteral("newPcbSha256")] =
        QString::fromLatin1(QCryptographicHash::hash(pcbBytes, QCryptographicHash::Sha256).toHex());
    journal[QStringLiteral("newManifestSha256")] =
        QString::fromLatin1(QCryptographicHash::hash(manBytes, QCryptographicHash::Sha256).toHex());
    QFile jf(QDir(r.projectDir).filePath(QStringLiteral(".eprj3-export.journal")));
    QVERIFY(jf.open(QIODevice::WriteOnly));
    jf.write(QJsonDocument(journal).toJson(QJsonDocument::Compact));
    jf.close();
    // 同时留一个 .prev，验证收尾会一并清掉。
    QFile prev(r.epcb2FilePath + QStringLiteral(".prev"));
    QVERIFY(prev.open(QIODevice::WriteOnly));
    prev.write(QByteArrayLiteral("stale"));
    prev.close();

    QString detail;
    const bool repaired = Eprj3Exporter::recoverInterruptedExport(r.projectDir, &detail);
    QVERIFY2(!repaired, qPrintable(detail));          // 无回滚
    QVERIFY(detail.contains(QStringLiteral("已完成")));
    QFile pcbAfter(r.epcb2FilePath);                   // PCB 原样保留
    QVERIFY(pcbAfter.open(QIODevice::ReadOnly));
    QCOMPARE(pcbAfter.readAll(), pcbBytes);
    pcbAfter.close();
    QVERIFY(!QFile::exists(QDir(r.projectDir).filePath(QStringLiteral(".eprj3-export.journal"))));
    QVERIFY(!QFile::exists(r.epcb2FilePath + QStringLiteral(".prev")));
}

// F15 恢复分支③：日志存在但 PCB 仍是旧的（进程在写 PCB 之前被杀）。
// 无需回滚，清理即可；PCB 与清单必须保持原样。
void Eprj3GeometryTests::journalWithUntouchedPcbNeedsNoRollback()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("untouched");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;
    const Eprj3ExportResult r = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(r.ok, qPrintable(r.errorMessage));

    QFile pcbBefore(r.epcb2FilePath);
    QVERIFY(pcbBefore.open(QIODevice::ReadOnly));
    const QByteArray pcbBytes = pcbBefore.readAll();
    pcbBefore.close();

    QJsonObject journal;
    journal[QStringLiteral("version")] = 2;
    journal[QStringLiteral("epcb2")] = QStringLiteral("PCB1.epcb2");
    journal[QStringLiteral("newPcbSha256")] = QStringLiteral("0000000000000000000000000000000000000000000000000000000000000000");
    journal[QStringLiteral("newManifestSha256")] = QStringLiteral("1111111111111111111111111111111111111111111111111111111111111111");
    QFile jf(QDir(r.projectDir).filePath(QStringLiteral(".eprj3-export.journal")));
    QVERIFY(jf.open(QIODevice::WriteOnly));
    jf.write(QJsonDocument(journal).toJson(QJsonDocument::Compact));
    jf.close();

    QString detail;
    QVERIFY(!Eprj3Exporter::recoverInterruptedExport(r.projectDir, &detail));
    QFile pcbAfter(r.epcb2FilePath);
    QVERIFY(pcbAfter.open(QIODevice::ReadOnly));
    QCOMPARE(pcbAfter.readAll(), pcbBytes);
    pcbAfter.close();
    QVERIFY(!QFile::exists(QDir(r.projectDir).filePath(QStringLiteral(".eprj3-export.journal"))));
}

// F15 恢复的安全性：.prev 若是被截断的备份（磁盘满）或陈旧文件，**绝不能**拿它回滚，
// 否则等于把用户工程换成坏文件。此时应移除新 PCB 并提示重新导出。
void Eprj3GeometryTests::corruptedBackupIsNotRolledBack()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("corruptprev");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;
    const Eprj3ExportResult r = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(r.ok, qPrintable(r.errorMessage));

    QFile oldPcb(r.epcb2FilePath);
    QVERIFY(oldPcb.open(QIODevice::ReadOnly));
    const QByteArray oldBytes = oldPcb.readAll();
    oldPcb.close();

    const QByteArray newBytes = QByteArray("NEW-PCB-") + oldBytes.left(32);
    QFile pcb(r.epcb2FilePath);
    QVERIFY(pcb.open(QIODevice::WriteOnly));
    pcb.write(newBytes);
    pcb.close();
    QFile prev(r.epcb2FilePath + QStringLiteral(".prev"));
    QVERIFY(prev.open(QIODevice::WriteOnly));
    prev.write(oldBytes.left(32));           // 截断的备份
    prev.close();

    QJsonObject journal;
    journal[QStringLiteral("version")] = 2;
    journal[QStringLiteral("epcb2")] = QStringLiteral("PCB1.epcb2");
    journal[QStringLiteral("newPcbSha256")] =
        QString::fromLatin1(QCryptographicHash::hash(newBytes, QCryptographicHash::Sha256).toHex());
    journal[QStringLiteral("newManifestSha256")] = QStringLiteral("stale");
    journal[QStringLiteral("prevPcbSha256")] =
        QString::fromLatin1(QCryptographicHash::hash(oldBytes, QCryptographicHash::Sha256).toHex());
    QFile jf(QDir(r.projectDir).filePath(QStringLiteral(".eprj3-export.journal")));
    QVERIFY(jf.open(QIODevice::WriteOnly));
    jf.write(QJsonDocument(journal).toJson(QJsonDocument::Compact));
    jf.close();

    QString detail;
    const bool repaired = Eprj3Exporter::recoverInterruptedExport(r.projectDir, &detail);
    QVERIFY2(repaired, qPrintable(detail));
    QVERIFY2(detail.contains(QStringLiteral("重新导出")), qPrintable(detail));
    QVERIFY2(!QFile::exists(r.epcb2FilePath), "truncated backup must not be restored as the PCB");
    QVERIFY(!QFile::exists(r.epcb2FilePath + QStringLiteral(".prev")));
    QVERIFY(!QFile::exists(QDir(r.projectDir).filePath(QStringLiteral(".eprj3-export.journal"))));
}

// F15：事务日志写不出来时必须中止导出。
// 否则进程在「PCB 已提交、清单未提交」之间被杀时，没有任何线索能发现不一致，
// 崩溃原子性会静默失效。这里用「把日志路径占成目录」确定性地制造写入失败。
void Eprj3GeometryTests::journalWriteFailureAbortsExport()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("nojournal");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;

    // 先建出工程目录，再在日志路径上放一个同名目录，令 QSaveFile 无法创建文件。
    const QString projectDir = QDir(dir.path()).filePath(opt.projectName);
    QVERIFY(QDir().mkpath(QDir(projectDir).filePath(QStringLiteral("pcb"))));
    QVERIFY(QDir().mkpath(QDir(projectDir).filePath(QStringLiteral(".eprj3-export.journal"))));

    const Eprj3ExportResult r = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(!r.ok, "export must abort when the transaction journal cannot be written");
    QVERIFY2(r.errorMessage.contains(QStringLiteral("事务日志")), qPrintable(r.errorMessage));
    // 中止后不得留下任何 PCB 或清单（旧工程未被改动）。
    QVERIFY(!QFile::exists(QDir(projectDir).filePath(QStringLiteral("pcb/PCB1.epcb2"))));
    QVERIFY(!QFile::exists(QDir(projectDir).filePath(opt.projectName + QStringLiteral(".eprj3"))));
}

// F15 自愈接线：`exportProject` 开头必须自动调用恢复逻辑。
// 直接的「中断现场 + 再导出成功」无法区分是否自愈——正常路径会把 PCB/清单/日志全部覆盖。
// 可区分的场景是：**中断现场 + 新导出在清单阶段失败**。此时 `restorePreviousPcb()`
// 用的是「动手前从磁盘读到的 PCB」：
//   · 有自愈 ⇒ 读到的已是真正的旧版本 ⇒ 回滚得到旧版本（正确）；
//   · 无自愈 ⇒ 读到的是中断时写坏的中间内容 ⇒ 回滚把坏内容当成上一版（错误）。
void Eprj3GeometryTests::reexportHealsInterruptedStateFirst()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("heal");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;

    const Eprj3ExportResult first = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(first.ok, qPrintable(first.errorMessage));
    QFile oldPcb(first.epcb2FilePath);
    QVERIFY(oldPcb.open(QIODevice::ReadOnly));
    const QByteArray oldBytes = oldPcb.readAll();
    oldPcb.close();
    const QString manifestPath = QDir(first.projectDir).filePath(opt.projectName + QStringLiteral(".eprj3"));

    // 构造中断现场：PCB 被换成中间内容、清单仍旧、日志 + 可信 .prev 存在。
    const QByteArray midBytes = QByteArray("INTERRUPTED-PCB-") + oldBytes.left(48);
    QFile pcb(first.epcb2FilePath);
    QVERIFY(pcb.open(QIODevice::WriteOnly));
    pcb.write(midBytes);
    pcb.close();
    QFile prev(first.epcb2FilePath + QStringLiteral(".prev"));
    QVERIFY(prev.open(QIODevice::WriteOnly));
    prev.write(oldBytes);
    prev.close();
    QJsonObject journal;
    journal[QStringLiteral("version")] = 2;
    journal[QStringLiteral("epcb2")] = QStringLiteral("PCB1.epcb2");
    journal[QStringLiteral("newPcbSha256")] =
        QString::fromLatin1(QCryptographicHash::hash(midBytes, QCryptographicHash::Sha256).toHex());
    journal[QStringLiteral("newManifestSha256")] = QStringLiteral("stale");
    journal[QStringLiteral("prevPcbSha256")] =
        QString::fromLatin1(QCryptographicHash::hash(oldBytes, QCryptographicHash::Sha256).toHex());
    QFile jf(QDir(first.projectDir).filePath(QStringLiteral(".eprj3-export.journal")));
    QVERIFY(jf.open(QIODevice::WriteOnly));
    jf.write(QJsonDocument(journal).toJson(QJsonDocument::Compact));
    jf.close();

    // 让新导出必在「清单阶段」失败：把清单路径换成目录，QSaveFile 无法打开。
    QVERIFY(QFile::remove(manifestPath));
    QVERIFY(QDir().mkpath(manifestPath));

    const Eprj3ExportResult second = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(!second.ok, "manifest stage must fail");
    QVERIFY2(second.errorMessage.contains(QStringLiteral("恢复原 PCB")), qPrintable(second.errorMessage));

    // 关键断言：回滚得到的是**真正的旧版本**，而不是中断时写坏的中间内容。
    QFile finalPcb(first.epcb2FilePath);
    QVERIFY(finalPcb.open(QIODevice::ReadOnly));
    const QByteArray finalBytes = finalPcb.readAll();
    finalPcb.close();
    QVERIFY2(!finalBytes.startsWith("INTERRUPTED-PCB-"),
             "without auto-recovery the interrupted content would be restored as the previous version");
    QCOMPARE(finalBytes, oldBytes);
    // 失败路径也必须清理事务残留。
    QVERIFY(!QFile::exists(QDir(first.projectDir).filePath(QStringLiteral(".eprj3-export.journal"))));
    QVERIFY(!QFile::exists(first.epcb2FilePath + QStringLiteral(".prev")));
}

// 彩色丝印：丝印层必须走 OBJ + BLOB（栅格图内嵌），而不是 1-bit 矢量 IMAGE。
// 这条分支此前只有动态测试覆盖。
void Eprj3GeometryTests::colorSilkEmitsObjAndBlobInsteadOfVectorSilk()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("colorsilk");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;

    Eprj3ExportInput in = simpleInput(200, 100);
    in.colorSilk = true;
    // 彩色丝印层是真彩色图（非二值）。
    QImage color(200, 100, QImage::Format_ARGB32);
    for (int y = 0; y < 100; ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(color.scanLine(y));
        for (int x = 0; x < 200; ++x) line[x] = qRgb(200, (x * 255) / 199, (y * 255) / 99);
    }
    in.topSilk = color;

    const Eprj3ExportResult r = Eprj3Exporter::exportProject(in, opt);
    QVERIFY2(r.ok, qPrintable(r.errorMessage));
    QCOMPARE(r.colorImageCount, 1);

    const QString text = epcb2Text(r.epcb2FilePath);
    QVERIFY(text.contains(QStringLiteral("\"type\":\"OBJ\"")));
    QVERIFY(text.contains(QStringLiteral("\"type\":\"BLOB\"")));
    QVERIFY(text.contains(QStringLiteral("top_silk_color.png")));
    QVERIFY(text.contains(QStringLiteral("data:image/png;base64,")));
    QVERIFY(text.contains(QStringLiteral("docType\":\"BLOB")));
    // 丝印层不应再有 layerId=3 的矢量 IMAGE。
    const QRegularExpression imgLayer3(QStringLiteral("\"type\":\"IMAGE\"[^\\n]*\"layerId\":3"));
    QVERIFY2(!imgLayer3.match(text).hasMatch(), "color silkscreen must not emit a vector silk IMAGE");
}

// 双面艺术画：背面三层必须写入，且底层（layerId 2/4/6）带 mirror=true。
void Eprj3GeometryTests::doubleSidedEmitsMirroredBottomLayers()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("double");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;

    Eprj3ExportInput in = simpleInput(200, 100);
    in.topSilk = layerImage(200, 100, true);      // 顶层丝印也给内容，凑齐 6 层
    in.doubleSided = true;
    in.bottomCopper = layerImage(200, 100, true);
    in.bottomMask = layerImage(200, 100, true);
    in.bottomSilk = layerImage(200, 100, true);   // 有内容才会输出，才能验证镜像标志

    const Eprj3ExportResult r = Eprj3Exporter::exportProject(in, opt);
    QVERIFY2(r.ok, qPrintable(r.errorMessage));
    // 空白图层按设计不输出（这里 bottomSilk 全黑，故只有 4 层：1/5/3 + 2/6 中的有内容者）。
    // 因此不断言固定层数，改为逐层验证「该出现的出现、底层必须镜像」。
    QCOMPARE(r.vectorLayerCount, 6);   // 顶 3 + 底 3 全部有内容

    const QString text = epcb2Text(r.epcb2FilePath);
    for (int lid : {2, 4, 6}) {
        const QRegularExpression re(QStringLiteral("\"type\":\"IMAGE\"([^\\n]*)\"layerId\":%1([^\\n]*)").arg(lid));
        const QRegularExpressionMatch m = re.match(text);
        QVERIFY2(m.hasMatch(), qPrintable(QStringLiteral("missing IMAGE for layer %1").arg(lid)));
        const QString whole = m.captured(0);
        QVERIFY2(whole.contains(QStringLiteral("\"mirror\":true")),
                 qPrintable(QStringLiteral("bottom layer %1 must be mirrored: %2").arg(lid).arg(whole.left(160))));
    }
    // 顶层不得被镜像。
    const QRegularExpression topRe(QStringLiteral("\"type\":\"IMAGE\"([^\\n]*)\"layerId\":1([^\\n]*)"));
    const QRegularExpressionMatch topM = topRe.match(text);
    QVERIFY(topM.hasMatch());
    QVERIFY(topM.captured(0).contains(QStringLiteral("\"mirror\":false")));
}

// LED 灯条：写入 Document 文档层 13（layerId 13 的 POLY），透光模式下才输出。
void Eprj3GeometryTests::ledStripsWrittenToDocumentLayer13()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("leds");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;

    Eprj3ExportInput in = simpleInput(200, 100);
    LEDStrip strip;
    strip.start = QPoint(20, 50);
    strip.end = QPoint(180, 50);
    strip.color = QColor(255, 240, 200);
    strip.radius = 30;
    in.ledStrips = QVector<LEDStrip>{strip};

    const Eprj3ExportResult r = Eprj3Exporter::exportProject(in, opt);
    QVERIFY2(r.ok, qPrintable(r.errorMessage));
    const QString text = epcb2Text(r.epcb2FilePath);
    // 注意：layerId 13 在 LAYER 声明表中恒存在，必须限定到 POLY 记录才算灯条。
    const QRegularExpression ledPoly(QStringLiteral("\"type\":\"POLY\"[^\\n]*\"layerId\":13"));
    QVERIFY2(ledPoly.match(text).hasMatch(), "LED strips must be written as POLY on layer 13");
    QVERIFY(text.contains(QStringLiteral("\"type\":\"POLY\"")));

    // 无灯条时不得出现 layerId 13。
    QTemporaryDir dir2 = makeDir();
    QVERIFY(dir2.isValid());
    opt.parentDirectory = dir2.path();
    const Eprj3ExportResult r2 = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(r2.ok, qPrintable(r2.errorMessage));
    const QString text2 = epcb2Text(r2.epcb2FilePath);
    QVERIFY2(!ledPoly.match(text2).hasMatch(), "no LED strips means no POLY on layer 13");
}

// 回滚本身也必须抗断电。旧实现回滚时先 QFile::remove(pcbPath) 再 rename(.prev→pcb)：
// 若在这两步之间断电，PCB 缺失而 .prev 仍在；下次恢复会落入「PCB 未被替换」分支，
// 并把 .prev 与日志一并删除 —— 唯一一份旧 PCB 就这样没了。
// 本用例构造「PCB 缺失 + .prev 可信 + 日志仍在」的现场，要求恢复器把 .prev 放回。
void Eprj3GeometryTests::crashDuringRollbackRestoresFromBackup()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("crashroll");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;

    const Eprj3ExportResult first = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(first.ok, qPrintable(first.errorMessage));
    QFile oldPcb(first.epcb2FilePath);
    QVERIFY(oldPcb.open(QIODevice::ReadOnly));
    const QByteArray oldBytes = oldPcb.readAll();
    oldPcb.close();
    const QString oldSha = QString::fromLatin1(
        QCryptographicHash::hash(oldBytes, QCryptographicHash::Sha256).toHex());

    // 现场：.prev 是可信的旧 PCB；PCB 已被上一次恢复删掉（尚未放回）；日志仍在。
    QFile prev(first.epcb2FilePath + QStringLiteral(".prev"));
    QVERIFY(prev.open(QIODevice::WriteOnly));
    prev.write(oldBytes);
    prev.close();
    QVERIFY(QFile::remove(first.epcb2FilePath));
    QJsonObject journal;
    journal[QStringLiteral("version")] = 2;
    journal[QStringLiteral("epcb2")] = QStringLiteral("PCB1.epcb2");
    journal[QStringLiteral("newPcbSha256")] = QStringLiteral("2222222222222222222222222222222222222222222222222222222222222222");
    journal[QStringLiteral("newManifestSha256")] = QStringLiteral("stale");
    journal[QStringLiteral("prevPcbSha256")] = oldSha;
    QFile jf(QDir(first.projectDir).filePath(QStringLiteral(".eprj3-export.journal")));
    QVERIFY(jf.open(QIODevice::WriteOnly));
    jf.write(QJsonDocument(journal).toJson(QJsonDocument::Compact));
    jf.close();

    QString detail;
    const bool repaired = Eprj3Exporter::recoverInterruptedExport(first.projectDir, &detail);
    QVERIFY2(repaired, qPrintable(detail));
    QVERIFY2(QFile::exists(first.epcb2FilePath), "PCB must be restored from .prev");
    QFile restored(first.epcb2FilePath);
    QVERIFY(restored.open(QIODevice::ReadOnly));
    QCOMPARE(restored.readAll(), oldBytes);
    restored.close();
    QVERIFY(!QFile::exists(first.epcb2FilePath + QStringLiteral(".prev")));
    QVERIFY(!QFile::exists(QDir(first.projectDir).filePath(QStringLiteral(".eprj3-export.journal"))));
}

// 恢复失败时**不能**把 .prev 与日志删掉。
// 旧代码在分支判完后无条件 QFile::remove(prevPath)/remove(journalPath)：若回滚写入失败
// （磁盘满、目标只读等），唯一可信的旧 PCB 备份与重试线索都被清掉，工程停在
// 「新 PCB + 旧清单」且再也无法自动恢复。
void Eprj3GeometryTests::failedRollbackKeepsBackupAndJournal()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("failroll");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;

    const Eprj3ExportResult first = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(first.ok, qPrintable(first.errorMessage));
    QFile oldPcb(first.epcb2FilePath);
    QVERIFY(oldPcb.open(QIODevice::ReadOnly));
    const QByteArray oldBytes = oldPcb.readAll();
    oldPcb.close();
    const QString oldSha = QString::fromLatin1(
        QCryptographicHash::hash(oldBytes, QCryptographicHash::Sha256).toHex());

    // 中断现场：PCB 已是新内容、清单仍旧、.prev 与日志可用。
    const QByteArray newBytes = QByteArray("NEW-PCB-") + oldBytes.left(48);
    {
        QFile pcb(first.epcb2FilePath);
        QVERIFY(pcb.open(QIODevice::WriteOnly));
        pcb.write(newBytes);
        pcb.close();
        QFile prev(first.epcb2FilePath + QStringLiteral(".prev"));
        QVERIFY(prev.open(QIODevice::WriteOnly));
        prev.write(oldBytes);
        prev.close();
    }
    QJsonObject journal;
    journal[QStringLiteral("version")] = 2;
    journal[QStringLiteral("epcb2")] = QStringLiteral("PCB1.epcb2");
    journal[QStringLiteral("newPcbSha256")] =
        QString::fromLatin1(QCryptographicHash::hash(newBytes, QCryptographicHash::Sha256).toHex());
    journal[QStringLiteral("newManifestSha256")] = QStringLiteral("stale");
    journal[QStringLiteral("prevPcbSha256")] = oldSha;
    const QString journalPath = QDir(first.projectDir).filePath(QStringLiteral(".eprj3-export.journal"));
    {
        QFile jf(journalPath);
        QVERIFY(jf.open(QIODevice::WriteOnly));
        jf.write(QJsonDocument(journal).toJson(QJsonDocument::Compact));
        jf.close();
    }

    // 让回滚写入必然失败：把目标 PCB 设为只读（QSaveFile 的替换提交会失败）。
    QVERIFY(QFile::setPermissions(first.epcb2FilePath,
                                  QFileDevice::ReadOwner | QFileDevice::ReadUser));
    QString detail;
    const bool repaired = Eprj3Exporter::recoverInterruptedExport(first.projectDir, &detail);
    QVERIFY2(!repaired, "setup: rollback is expected to fail here");
    // 失败时必须保留备份与日志，下一次才能重试。
    QVERIFY2(QFile::exists(first.epcb2FilePath + QStringLiteral(".prev")),
             "failed rollback must keep .prev");
    QVERIFY2(QFile::exists(journalPath), "failed rollback must keep the journal");
    // 还原可写权限，让下一次恢复能够成功。
    QFile::setPermissions(first.epcb2FilePath,
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                          QFileDevice::ReadUser | QFileDevice::WriteUser);
    QString detail2;
    const bool second = Eprj3Exporter::recoverInterruptedExport(first.projectDir, &detail2);
    QVERIFY2(second, qPrintable(detail2));
    QFile back(first.epcb2FilePath);
    QVERIFY(back.open(QIODevice::ReadOnly));
    QCOMPARE(back.readAll(), oldBytes);
    back.close();
    QVERIFY(!QFile::exists(first.epcb2FilePath + QStringLiteral(".prev")));
    QVERIFY(!QFile::exists(journalPath));
}

// 恢复失败（.prev/日志被保留）之后，exportProject 不能再往下走：
// 它会读当前磁盘上的 PCB 当作“上一版本”去备份，覆盖掉那份可信的旧备份；
// 若随后写 PCB 又失败，还会把刚被保护下来的日志一并删掉，工程停在
// 「新 PCB + 旧清单」且再无恢复线索。
void Eprj3GeometryTests::exportRefusesToStartWhenRecoveryFailed()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("guard");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;

    const Eprj3ExportResult first = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(first.ok, qPrintable(first.errorMessage));
    QFile oldPcb(first.epcb2FilePath);
    QVERIFY(oldPcb.open(QIODevice::ReadOnly));
    const QByteArray oldBytes = oldPcb.readAll();
    oldPcb.close();
    const QString oldSha = QString::fromLatin1(
        QCryptographicHash::hash(oldBytes, QCryptographicHash::Sha256).toHex());

    const QByteArray newBytes = QByteArray("NEW-PCB-") + oldBytes.left(48);
    {
        QFile pcb(first.epcb2FilePath);
        QVERIFY(pcb.open(QIODevice::WriteOnly));
        pcb.write(newBytes);
        pcb.close();
        QFile prev(first.epcb2FilePath + QStringLiteral(".prev"));
        QVERIFY(prev.open(QIODevice::WriteOnly));
        prev.write(oldBytes);
        prev.close();
    }
    QJsonObject journal;
    journal[QStringLiteral("version")] = 2;
    journal[QStringLiteral("epcb2")] = QStringLiteral("PCB1.epcb2");
    journal[QStringLiteral("newPcbSha256")] =
        QString::fromLatin1(QCryptographicHash::hash(newBytes, QCryptographicHash::Sha256).toHex());
    journal[QStringLiteral("newManifestSha256")] = QStringLiteral("stale");
    journal[QStringLiteral("prevPcbSha256")] = oldSha;
    const QString journalPath = QDir(first.projectDir).filePath(QStringLiteral(".eprj3-export.journal"));
    {
        QFile jf(journalPath);
        QVERIFY(jf.open(QIODevice::WriteOnly));
        jf.write(QJsonDocument(journal).toJson(QJsonDocument::Compact));
        jf.close();
    }

    // 让回滚必然失败（PCB 只读）。
    QVERIFY(QFile::setPermissions(first.epcb2FilePath,
                                  QFileDevice::ReadOwner | QFileDevice::ReadUser));

    const Eprj3ExportResult second = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(!second.ok, "export must refuse to start while recovery artifacts remain");

    // 可信备份与日志必须保持原样（不能被这次失败的导出覆盖/删除）。
    QVERIFY2(QFile::exists(journalPath), "journal must survive the refused export");
    QFile prevAfter(first.epcb2FilePath + QStringLiteral(".prev"));
    QVERIFY2(prevAfter.open(QIODevice::ReadOnly), ".prev must survive the refused export");
    QCOMPARE(prevAfter.readAll(), oldBytes);
    prevAfter.close();

    QFile::setPermissions(first.epcb2FilePath,
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                          QFileDevice::ReadUser | QFileDevice::WriteUser);
}

// 事务日志损坏（截断/非 JSON/缺关键字段）时，绝不能把它当成“无需回滚”：
// 旧逻辑 fromJson().object() 得到空对象 ⇒ 所有摘要为空 ⇒ 落入末尾 else“未发现不一致”，
// 随后把 .prev 与日志一并删除 —— 唯一可信的旧 PCB 备份就这么没了。
// 正确做法：识别为不可解析，保留 .prev 与日志，交人工检查。
void Eprj3GeometryTests::corruptJournalKeepsBackupAndJournal()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("corruptj");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;

    const Eprj3ExportResult first = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(first.ok, qPrintable(first.errorMessage));
    QFile oldPcb(first.epcb2FilePath);
    QVERIFY(oldPcb.open(QIODevice::ReadOnly));
    const QByteArray oldBytes = oldPcb.readAll();
    oldPcb.close();

    // 放一份可信备份与一份损坏的日志（截断的 JSON）。
    {
        QFile prev(first.epcb2FilePath + QStringLiteral(".prev"));
        QVERIFY(prev.open(QIODevice::WriteOnly));
        prev.write(oldBytes);
        prev.close();
    }
    const QString journalPath = QDir(first.projectDir).filePath(QStringLiteral(".eprj3-export.journal"));
    {
        QFile jf(journalPath);
        QVERIFY(jf.open(QIODevice::WriteOnly));
        jf.write("{\"version\":2,\"epcb2\":\"PCB1.epcb2\",\"newPc");
        jf.close();
    }

    QString detail;
    QVERIFY(!Eprj3Exporter::recoverInterruptedExport(first.projectDir, &detail));
    QVERIFY2(QFile::exists(first.epcb2FilePath + QStringLiteral(".prev")),
             "corrupt journal must not cause .prev deletion");
    QVERIFY2(QFile::exists(journalPath), "corrupt journal must be preserved for inspection");
    QVERIFY2(detail.contains(QStringLiteral("损坏")) || detail.contains(QStringLiteral("无法")),
             qPrintable(detail));
}

// 清单提交失败后，restorePreviousPcb() 也不一定成功（磁盘满/权限变化——正是清单写失败
// 的同一原因）。旧代码无论 restored 真假都删 .prev 与日志：一旦恢复失败，磁盘停在
// 「新 PCB + 旧清单」，唯一能回滚的备份与线索没了，工程永久不一致且不再自愈。
// 正确做法：恢复失败也必须保留 .prev 与日志，等下次导出时 recoverInterruptedExport 重试。
void Eprj3GeometryTests::manifestFailureKeepsBackupWhenRestoreFails()
{
    QTemporaryDir dir = makeDir();
    QVERIFY(dir.isValid());
    Eprj3ExportOptions opt;
    opt.parentDirectory = dir.path();
    opt.projectName = QStringLiteral("mfest");
    opt.widthMm = 100.0;
    opt.heightMm = 50.0;

    const Eprj3ExportResult first = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    QVERIFY2(first.ok, qPrintable(first.errorMessage));
    QFile oldPcb(first.epcb2FilePath);
    QVERIFY(oldPcb.open(QIODevice::ReadOnly));
    const QByteArray oldBytes = oldPcb.readAll();
    oldPcb.close();

    const QString manifestPath = QDir(first.projectDir).filePath(opt.projectName + QStringLiteral(".eprj3"));
    QFile::remove(manifestPath);
    QDir().mkpath(manifestPath);   // 让清单提交必定失败

    qputenv("PCBLG_TEST_FAIL_RESTORE_PCB", "1");
    const Eprj3ExportResult second = Eprj3Exporter::exportProject(simpleInput(200, 100), opt);
    qunsetenv("PCBLG_TEST_FAIL_RESTORE_PCB");

    QVERIFY2(!second.ok, "manifest commit must fail");
    QVERIFY2(second.errorMessage.contains(QStringLiteral("恢复原 PCB 文件失败")),
             qPrintable(second.errorMessage));
    const QString journalPath = QDir(first.projectDir).filePath(QStringLiteral(".eprj3-export.journal"));
    const QString prevPath = first.epcb2FilePath + QStringLiteral(".prev");
    QVERIFY2(QFile::exists(prevPath), "restore failure must keep .prev");
    QVERIFY2(QFile::exists(journalPath), "restore failure must keep the journal");

    // 故障解除后再恢复：应能把 PCB 回滚到旧版本并清理残留。
    QString detail;
    const bool repaired = Eprj3Exporter::recoverInterruptedExport(first.projectDir, &detail);
    QVERIFY2(repaired, qPrintable(detail));
    QFile finalPcb(first.epcb2FilePath);
    QVERIFY(finalPcb.open(QIODevice::ReadOnly));
    QCOMPARE(finalPcb.readAll(), oldBytes);
    finalPcb.close();
    QVERIFY(!QFile::exists(prevPath));
    QVERIFY(!QFile::exists(journalPath));
}

QTEST_MAIN(Eprj3GeometryTests)
#include "tst_eprj3_geometry.moc"
