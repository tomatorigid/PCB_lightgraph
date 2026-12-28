#ifndef ARKNIGHTSPASSDIALOG_H
#define ARKNIGHTSPASSDIALOG_H

#include "boardshape.h"

#include <QDialog>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QVector>

class QLabel;
class QPushButton;
class PassAssetServer;
class WebView2HostWidget;

struct ArknightsPassRegionSpec {
    QString name;
    QVector<QVector<QPointF>> polygonsNorm; // 每个多边形为归一化 [0..1]×[0..1] 顶点序列
};

struct ArknightsPassImportPayload {
    QImage image;
    QImage reliefMask;           // 像素级文字与花纹突起遮罩（白=35μm 强制铺铜突起，黑=平面）
    bool embossTextAndPattern = true; // 默认启用文字与花纹 35μm 铜厚突起
    int targetSide = 2;          // 0 = 仅正面, 1 = 仅背面, 2 = 双面导入（默认）
    bool isColorSilk = true;     // true = 彩色丝印（彩印，默认）, false = 普通丝印
    bool syncBoardShape = true;  // 是否同步物理尺寸、板框轮廓、挂绳孔与图层区域
    QString cardType;            // "pass" | "badge"
    QString orientation;         // "vertical" | "horizontal"
    QString title;               // 角色/姓名，用于临时文件命名和提示
    double widthMm = 50.0;
    double heightMm = 100.0;
    int cornerRadiusPct = 0;
    QVector<QPointF> customOutlineNorm;
    QVector<ArknightsPassRegionSpec> regions;
    bool holeEnabled = false;
    int holeShape = BoardShapeConfig::Slot;
    int holePreset = BoardShapeConfig::Custom;
    int holePosXPct = 50;
    int holePosYPct = 4;
    int holeDiameterPct = 6;
    int holeSlotLengthPct = 45;
};

class ArknightsPassDialog : public QDialog {
    Q_OBJECT
public:
    explicit ArknightsPassDialog(QWidget* parent = nullptr);
    ~ArknightsPassDialog() override;

    void retranslateUi();
    QString serverUrl() const;

signals:
    void importRequested(const ArknightsPassImportPayload& payload, QString* outError);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void openInSystemBrowser();
    void reloadPage();

    PassAssetServer* m_server = nullptr;
    WebView2HostWidget* m_webHost = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_btnReload = nullptr;
    QPushButton* m_btnOpenBrowser = nullptr;
};

#endif // ARKNIGHTSPASSDIALOG_H
