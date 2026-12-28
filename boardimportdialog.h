#ifndef BOARDIMPORTDIALOG_H
#define BOARDIMPORTDIALOG_H

#include "boardshape.h"

#include <QDialog>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QVector>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QSlider;
class QWidget;
class CropMaskCanvas;

class BoardImportDialog : public QDialog {
    Q_OBJECT
public:
    struct InitialState {
        bool isDoubleSided = false;
        bool isColorSilk = false;
        bool starterLocked = false;
        qint64 maxImportPixels = 16000000;
        // 可选：预填充当前工程的原图/裁剪/板框状态（全程不锁定，正面、背面、板框尺寸与模式均可随时自由调整）
        int initialActiveSide = 0; // 0=正面, 1=背面
        QString initialFrontPath;
        QImage fallbackFrontImage;
        double initialFrontZoom = 1.0;
        QPointF initialFrontPanNorm{0.0, 0.0};
        QString initialBackPath;
        QImage fallbackBackImage;
        double initialBackZoom = 1.0;
        QPointF initialBackPanNorm{0.0, 0.0};
        bool hasInitialBoardState = false;
        double initialWidthMm = 100.0;
        double initialHeightMm = 100.0;
        int initialCornerRadiusPct = 0;
        QVector<QPointF> initialCustomOutlineNorm;
        QString initialDxfPath;
    };

    struct Result {
        bool accepted = false;
        bool isDoubleSided = false;
        bool isColorSilk = false;
        QString frontSourcePath;
        QString backSourcePath;
        QImage croppedFront;
        QImage croppedBack;
        double frontZoom = 1.0;
        QPointF frontPanNorm{0.0, 0.0};
        double backZoom = 1.0;
        QPointF backPanNorm{0.0, 0.0};
        double widthMm = 100.0;
        double heightMm = 100.0;
        int cornerRadiusPct = 0;
        QVector<QPointF> customOutlineNorm;
        QString dxfPath;
    };

    explicit BoardImportDialog(const InitialState& init, QWidget* parent = nullptr);
    ~BoardImportDialog() override;

    Result resultData() const { return m_result; }

    // 便于自动化测试或快捷初始化时直接注入路径
    void setFrontImagePath(const QString& path);
    void setBackImagePath(const QString& path);
    int activeSideIndex() const { return m_activeSide; }
    bool loadDxfOutlinePath(const QString& dxfPath, QString* outError = nullptr);
    bool loadAlphaMaskImagePath(const QString& pngPath, QString* outError = nullptr);
    void selectAlphaIsland(int index);
    int alphaIslandCount() const { return m_alphaResult.islands.size(); }
    int selectedAlphaIsland() const { return m_selectedIslandIndex; }

signals:
    void aiPreprocessRequested(const QImage& currentImage, int activeSide);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    enum ShapeMode {
        ShapeRect = 0,
        ShapeCircle = 1,
        ShapeAlpha = 2,
        ShapeDxf = 3
    };

    enum SizePreset {
        PresetMax100 = 0,
        PresetBankCard = 1,
        PresetRound80 = 2,
        PresetCustom = 3
    };

    struct SideCropState {
        QString path;
        QImage rawImage;
        bool hasTransparentPixels = false;
        double zoom = 1.0;        // 相对「恰好覆盖蒙版(cover)」的缩放倍率（>=1.0，防止边框包含虚无）
        QPointF panNorm{0.0, 0.0};// 相对蒙版宽高的平移偏移（严格约束在图片覆盖范围内）
    };

    struct CoverageCheckResult {
        bool valid = true;
        double transparentRatio = 0.0;
        QImage invalidOverlay;
    };

    void loadSideImage(int sideIdx, const QString& path);
    void clampSideCrop(int sideIdx);
    CoverageCheckResult checkSideCoverage(int sideIdx) const;
    void rebuildAlphaOutline(bool autoFitFrontView, bool autoUpdateDims);
    void fitFrontToSelectedIsland();
    void applyPreset(SizePreset preset, bool keepCardOrientation = false);
    void applyMax100FromFrontAspect();
    void syncCanvasState();
    void updateFreeFabWarning();
    void refreshUiState();
    QImage renderCroppedImage(int sideIdx, const QSize& outPx) const;
    QSize computeOutputPixelSize() const;
    int computeCornerRadiusPct() const;
    void onConfirmImport();

    InitialState m_init;
    Result m_result;

    ShapeMode m_shapeMode = ShapeRect;
    SizePreset m_preset = PresetMax100;
    bool m_bankCardPortrait = false;
    int m_activeSide = 0; // 0=Front, 1=Back
    SideCropState m_sides[2];

    // 透明 PNG 自动抠边状态（默认直接使用正面透明图，也可单独加载一张透明图作为边框）
    QImage m_externalAlphaImage;
    QString m_externalAlphaPath;
    BoardShape::AlphaOutlineResult m_alphaResult;
    int m_selectedIslandIndex = 0;
    bool m_pickingIslandMode = false;

    QVector<QPointF> m_dxfOutlineNorm;
    double m_dxfOrigWidthMm = 0.0;
    double m_dxfOrigHeightMm = 0.0;
    QString m_dxfPath;
    bool m_updatingDims = false;
    double m_lockedAspect = 1.0; // W / H

    // UI 控件
    CropMaskCanvas* m_canvas = nullptr;
    QWidget* m_sideTabBar = nullptr;
    QPushButton* m_btnTabFront = nullptr;
    QPushButton* m_btnTabBack = nullptr;
    QSlider* m_zoomSlider = nullptr;
    QLabel* m_zoomValLabel = nullptr;
    QPushButton* m_btnFitCover = nullptr;

    QRadioButton* m_radioBacklit = nullptr;
    QRadioButton* m_radioDouble = nullptr;
    QRadioButton* m_radioNormalSilk = nullptr;
    QRadioButton* m_radioColorSilk = nullptr;
    QLineEdit* m_frontEdit = nullptr;
    QPushButton* m_btnFrontBrowse = nullptr;
    QLabel* m_frontInfo = nullptr;
    QWidget* m_backRowWidget = nullptr;
    QLineEdit* m_backEdit = nullptr;
    QPushButton* m_btnBackBrowse = nullptr;
    QLabel* m_backInfo = nullptr;
    QPushButton* m_btnAiPreprocess = nullptr;

    QRadioButton* m_radioShapeRect = nullptr;
    QRadioButton* m_radioShapeCircle = nullptr;
    QRadioButton* m_radioShapeAlpha = nullptr;
    QRadioButton* m_radioShapeDxf = nullptr;
    QWidget* m_alphaPanel = nullptr;
    QDoubleSpinBox* m_spinAlphaExpandMm = nullptr;
    QSlider* m_sliderAlphaSmooth = nullptr;
    QLabel* m_alphaSmoothValLabel = nullptr;
    QComboBox* m_comboAlphaIsland = nullptr;
    QLabel* m_alphaStatusLabel = nullptr;
    QPushButton* m_btnAlphaFitSubject = nullptr;
    QPushButton* m_btnAlphaPickExternal = nullptr;
    QPushButton* m_btnAlphaUseFront = nullptr;
    QPushButton* m_btnLoadDxf = nullptr;
    QLabel* m_dxfInfoLabel = nullptr;

    QPushButton* m_btnPresetMax100 = nullptr;
    QPushButton* m_btnPresetBankCard = nullptr;
    QPushButton* m_btnPresetBankFlip = nullptr;
    QPushButton* m_btnPresetRound80 = nullptr;

    QDoubleSpinBox* m_spinW = nullptr;
    QDoubleSpinBox* m_spinH = nullptr;
    QCheckBox* m_chkLockAspect = nullptr;
    QDoubleSpinBox* m_spinCornerMm = nullptr;
    QLabel* m_cornerMmLabel = nullptr;
    QLabel* m_coverageWarnLabel = nullptr;
    QLabel* m_freeFabWarnLabel = nullptr;
    QLabel* m_outputSummaryLabel = nullptr;
    QPushButton* m_btnOk = nullptr;
};

#endif // BOARDIMPORTDIALOG_H
