#ifndef EPRJ3EXPORTER_H
#define EPRJ3EXPORTER_H

#include "boardshape.h"
#include "ledstrip.h"
#include <QImage>
#include <QSize>
#include <QString>
#include <QVector>

/**
 * @brief 嘉立创 EDA 专业版 .eprj3 文件夹化工程导出参数
 */
struct Eprj3ExportOptions {
    QString parentDirectory;       // 导出目标父目录（实际工程位于 parentDirectory/<projectName>/）
    QString projectName;           // 工程名（文件夹名及 <projectName>.eprj3 文件名）
    double widthMm = 100.0;        // PCB 物理宽度 (mm)
    double heightMm = 75.0;        // PCB 物理高度 (mm)
    bool simplifyContours = false; // 是否对像素轮廓做轻度 Douglas-Peucker 简化以减小体积
};

/**
 * @brief 导出 .eprj3 所需的全部图层与工艺输入
 */
struct Eprj3ExportInput {
    // 原始未反色图层（二值层中白色 >128 表示存在特征；彩色丝印层为全彩 RGB/ARGB32 图）
    QImage topCopper;
    QImage topMask;
    QImage topSilk;

    // 背面图层：
    // - 透光模式：仅 bottomMask 有效（正面视角坐标，不镜像）；
    // - 双面模式：bottomCopper / bottomMask / bottomSilk 为背面正读坐标（导出到顶视 PCB 坐标系时自动水平镜像对齐）。
    QImage bottomCopper;
    QImage bottomMask;
    QImage bottomSilk;

    bool doubleSided = false;
    bool colorSilk = false;
    QString surfaceFinishKey;      // "沉金 (金黄色)" / "喷锡 (银色)" / "OSP (玫瑰金)"
    QString maskColorKey;          // "蓝色" / "黑色" / "红色" / "绿色" / "白色" / "黄色" / "紫色"
    BoardShapeConfig boardShape;   // 圆角与钥匙链贯通孔
    QVector<LEDStrip> ledStrips;   // 透光模式灯条位置参考（写入 Document 文档层 13）
    QSize sourceSize;              // 原图像素尺寸
};

struct Eprj3ExportResult {
    bool ok = false;
    QString projectDir;            // 生成的工程根目录：<parentDirectory>/<projectName>
    QString eprj3FilePath;         // 生成的清单文件：<projectDir>/<projectName>.eprj3
    QString epcb2FilePath;         // 生成的 PCB 文件：<projectDir>/pcb/PCB1.epcb2
    QString errorMessage;
    int vectorLayerCount = 0;      // 导出的矢量 IMAGE 图层数量
    int colorImageCount = 0;       // 导出的彩色丝印 OBJ+BLOB 数量
    int totalSubpaths = 0;         // 矢量化总轮廓环数
};

class Eprj3Exporter {
public:
    static QString sanitizeProjectName(const QString& rawName);
    static QString defaultProjectsDirectory();
    static Eprj3ExportResult exportProject(const Eprj3ExportInput& input, const Eprj3ExportOptions& options);

    // F15：若某工程目录里残留导出事务日志（说明上次导出在 PCB 与清单两次提交之间被中断），
    // 回滚到一致状态（删掉半成品 PCB，保留原清单）。返回是否做过修复。
    static bool recoverInterruptedExport(const QString& projectDirPath, QString* outDetail = nullptr);
};

#endif // EPRJ3EXPORTER_H
