#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>

class QSplitter;
#include <QImage>
#include <QLabel>
#include <QSlider>
#include <QPushButton>
#include <QMap>
#include <QVector>
#include <QPoint>
#include <QComboBox>
#include <QPainter>
#include <QCheckBox>
#include <QRadioButton>
#include <QGroupBox>
class QAction;
class QDialog;
class QTimer;
class QPropertyAnimation;
class QMenu;
class QStackedWidget;
class QButtonGroup;
class Pcb3DPreviewWidget;
#include "imageprocessor.h"
#include "edgesharpener.h"
#include "ledlayoutengine.h"
#include "backlightassembly.h"
#include "layergenerator.h"
#include "progressiverendercontroller.h"
#include "regionmodel.h"
#include "regionselection.h"
#include "applang.h"
#include "boardshape.h"
#include "eprj3exporter.h"
#include "tutorialguide.h"
#include <QPointer>
#include <QJsonArray>
#include <memory>
class QListWidget;
class RegionSlider;
class QVBoxLayout;
class QScrollArea;
class QSpinBox;
class McpServer;
class AutomationUi;
class QVariantAnimation;
class QShowEvent;
class TutorialGuideController;

class MainWindow : public QMainWindow {
    Q_OBJECT

    struct PreviewState {
        double zoom = 1.0;
        QPointF pan = QPointF(0, 0);
        bool isPanning = false;
        QPoint lastPanPos;
    };

public:
    enum class ArtMode { Backlit = 0, DoubleSided = 1 };
    enum class SilkMode { Normal = 0, Color = 1 };
    enum class PreviewMode { Mode2D = 0, Mode3D = 1 };
    enum class BoardSide { Front = 0, Back = 1 };
    enum class TutorialTrack { BasicBacklit = 0, ColorDoubleSided = 1 };

private:
    struct SideControlState {
        int goldThresh = 45;
        int silkThresh = 180;
        int transThresh = 120;
        int copperDepth = 150;
        bool speckEnable = false;
        int speckMinArea = 0;
        bool edgeSpeckEnable = false;
        int edgeSpeckMinArea = 0;
        bool edgeSmoothEnable = false;
        int edgeSmoothRadius = 8;
        bool globalMeshEnable = false;
        int globalMeshShape = 0;
        int globalMeshArrangement = 0;
        int globalMeshPitch = 8;
        int globalMeshAngle = 0;
        int globalMeshJitter = 0;
        int globalMeshPolarity = 0;
        int globalMeshVariation = 0;
        int globalMeshGrayMin = 0;
        int globalMeshGrayMax = 100;
        bool bareSubstrateEnable = false;
        bool bareSubstrateGrayMode = true;
        int bareSubstrateGrayA = 20;
        int bareSubstrateGrayB = 65;
        int bareSubstrateColorSimilarity = 80;
        bool edgeEnable = false;
        bool edgeStroke = true;
        int edgeThreshMin = 50;
        int edgeThreshMax = 200;
        int autoInvert = 10;
        bool useMetalEdge = false;
        bool exposeMetalEdge = true;
        int edgeWidth = 1;
    };

    struct SideDocument {
        QImage origin;
        QString tempImagePath;
        QString originalSourcePath;
        double cropZoom = 1.0;
        QPointF cropPanNorm = QPointF(0.0, 0.0);
        qint64 tempImageMTimeMs = -1;
        qint64 tempImageSize = -1;
        SideControlState controls;
        Regions::Model regions;

        QImage previewComposite;
        QImage previewComposite3D;
        QImage rawCopper;
        QImage rawMask;
        QImage rawSilk;
        QImage rawBottom;
        QImage ledGlowMap;
        QMap<QString, QImage> previewLayers;
        QMap<QString, QImage> exportLayers;
        quint64 fullResolutionGeneration = 0;
        quint64 enigPixels = 0;
        quint64 enigTotalPixels = 0;
        bool enigAuthoritative = false;

        double previewZoom = 1.0;
        QPointF previewPan = QPointF(0, 0);
    };

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();
    bool eventFilter(QObject *obj, QEvent *event) override;
protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

private slots:
    void loadAndProcess();
    void loadAndProcessWithInitialImage(const QString& initialFrontPath);
    void updateProcess();
    void exportLayers();
    void exportEprj3Project();
    void saveProject();
    void importProject();
    void openPaintEditor();
    void autoSuggestLEDs();
    void openFilterPreprocessDialog();
    void openDouglasPeuckerDialog();
    void openStrokeAdvancedDialog();
    void openColorSettingsDialog();
    void open3DLightingSettingsDialog();
    void saveCurrent3DLightingSettings() const;
    void showWelcomeDialog(bool forceShow = false);
    void resetAllSettings();
    void automationSetExpanded(QObject* object, bool expanded);

private:
    void setupUI();
    void setupAutomation();
    void setupTutorial();
    QVector<TutorialStep> buildBasicTutorialSteps();
    QVector<TutorialStep> buildColorDoubleSidedTutorialSteps();
    void startTutorial(bool markCompletedOnDismiss = true, int stepIndex = 0, bool lockBasicMode = false);
    void startColorDoubleSidedTutorial(int stepIndex = 0);
    bool isTutorialBasicModeLocked() const;
    QJsonObject automationCall(const QString& name, const QJsonObject& args);
    QJsonObject automationPreviewState(const QString& view) const;
    QLabel* automationPreviewLabel(const QString& view) const;
    QMap<QLabel*, QPointer<QVariantAnimation>> m_previewAnimations;
    QMap<QLabel*, Qt::MouseButtons> m_remotePointerButtons;
    McpServer* m_mcpServer = nullptr;
    void showMcpSettings();
    void configureMcp();
    void applyMcpState();
    QString mcpStatusText() const;
    AutomationUi* m_automationUi = nullptr;
    QLabel* m_enigRatioLabel = nullptr;
    quint64 m_enigPixels = 0;
    quint64 m_enigTotalPixels = 0;
    bool m_enigAuthoritative = false;
    void updateControlWidth();
    // 自动化：把控件所在的可折叠分组展开（展开=启用），供 ui_act 前置调用。
    // 展开 control 所在的折叠分组；返回是否确实展开了至少一个分组（供 ui_act 只在需要时重试）。
    bool expandCollapsibleGroupFor(QWidget *control);
    void setupRegionUI(QVBoxLayout* layout);
    void refreshRegionUI();
    void meshUIChanged(bool dragging);
    void startAutoSegment();
    void toggleAutoMesh();
    Regions::Parameters globalRegionParameters() const;
    Regions::Edge globalEdgeSettings() const;
    void setGlobalRegionParameters(const Regions::Parameters& values);
    void trackGlobalRegionSlider(QSlider* slider);
    void beginRegionSlider(QSlider* slider);
    void endRegionSlider(QSlider* slider);
    void undoRegionChange(bool redo);
    void cancelRegionGesture();
    void setRegionEditing(bool enabled);
    void setRegionTool(Regions::Tool tool);
    void selectRegion(quint32 id);
    void startRegionSelection(const QPoint& point, Regions::Operation operation, const QPainterPath* geometry = nullptr);
    bool handleRegionEvent(QLabel* label, QEvent* event);
    bool regionPoint(QLabel* label, const QPointF& point, QPointF& result, bool outside = false) const;
    void updateGesturePath();
    void refreshRegionPreviews();
    void scheduleRegionOverlay();
    void paintRegionOverlay(QPainter& painter, const QRectF& target);
    QJsonObject projectArgs() const;
    bool validateProjectArgs(const QJsonObject& root, const QSize& size, QVector<Regions::Region>& regions) const;
    void applyProjectArgs(const QJsonObject& root, const QVector<Regions::Region>& regions);

    /**
     * @brief 按指定阶段尺寸生成预览，并在完整分辨率阶段更新导出数据
     * @param targetSize 当前阶段的渲染尺寸
     * @param generation 当前请求所属的渲染代次
     * @param authoritative 是否允许本阶段结果更新导出数据
     */
    void renderAtSize(const QSize& targetSize, quint64 generation, bool authoritative);
    // 获取当前阶段稳定的渲染输入图像（同一源图+同一目标尺寸时复用缓存，
    // 保证 EdgeSharpener/ImageProcessor 的 cacheKey 缓存能跨帧生效）。
    QImage renderOriginForSize(const QSize& targetSize);
    // 内容容器展开/收起动画（maximumHeight/Width 动画，180ms InOutCubic；horizontal=true 时横向）
    void toggleContent(QWidget *content, bool expand, bool horizontal = false);
    QSlider* createSlider(QString title, int min, int max, int def, class QVBoxLayout* layout);
    void bindSliderLabelEdit(QLabel* label, QSlider* slider);
    void openInlineSliderEditor(QLabel* label, QSlider* slider);
    QString sliderTitle(const QSlider* slider) const;
    void updateSliderLabelText(QSlider* slider);
    QString currentSurfaceFinishKey() const;
    QString currentMaskColorKey() const;
    void applyLanguage(AppLang::Language lang, bool persist = true);
    void retranslateUi();
    int activeSideIndex() const;
    bool isColorSilkMode() const;
    bool isDoubleSidedMode() const;
    bool isViewing2DBacklitBack() const;
    void setArtMode(ArtMode mode, bool interactivePrompt = true);
    void setSilkMode(SilkMode mode);
    void setPreviewMode(PreviewMode mode);
    void updatePreviewEmptyState();
    void setPreviewSide(BoardSide side);
    void updateModeUIState();
    void updatePreviewHeaderUi();
    void updateLayerPanelTitles();
    void saveActiveSideFromUI();
    void loadActiveSideToUI();
    SideControlState readSideControlsFromUI() const;
    void applySideControlsToUI(const SideControlState& state);
    QJsonObject sideControlsToJson(const SideControlState& state) const;
    SideControlState sideControlsFromJson(const QJsonObject& controls, const SideControlState& fallback) const;
    void renderInactiveSideIfNeeded();
    void renderBothSidesIfSharedChanged();
    void buildBacklitBackPreview(
        const QImage& rawBottom,
        const QImage& rawCopper,
        const QVector<LEDStrip>& strips,
        int ledRadVal,
        bool lightsEnabled,
        bool show2DOverlay,
        int ledIntensity,
        const QString& maskColorName,
        QImage& outBackComposite2D,
        QImage& outBackComposite3D,
        QImage& outFrontEmissive,
        QImage& outBackEmissive) const;
    void setPreviewDropHighlight(bool active);
    void sync3DPreview(bool force = false);
    BoardShapeConfig currentBoardShape() const;
    void applyBoardShapeToUI(const BoardShapeConfig& cfg);
    void updateBoardShapePresetCoords();
    void updateSlotLengthRange();
    void updateBoardShapeControlState();
    bool loadBackImageFromPath(const QString& filePath, bool alreadyInTemp = false, bool triggerRender = true);
    bool openBoardCropDialog(bool forceDoubleSided, int initialActiveSide, bool preserveBackControls,
                             const QString& initialFrontPath = QString());
    bool loadDoubleSidedImages(const QString& frontPath, const QString& backPath, bool preserveBackControls = false);
    bool exportAllLayersToDirectory(const QString& directory);
    Eprj3ExportResult exportEprj3ToDirectory(const Eprj3ExportOptions& options);
    void showEprj3ExportResultDialog(const Eprj3ExportResult& res,
                                     bool hasPreDetectedJlc = false,
                                     const QString& preDetectedExe = QString(),
                                     const QString& preDetectedMode = QString());
    QImage current2DDisplayComposite() const;
    float distanceToSegment(QPoint p, QPoint v, QPoint w);
    void updateCompositePreview(const QImage& img);
    void updateLayerPreview(QLabel* label, const QImage& img, PreviewState& state);
    bool mapLabelToImage(const QPoint& labelPos, QPoint& imgPos) const;
    void clampPreviewPan();
    void clampPreviewPan(QLabel* label, const QImage& img, PreviewState& state);
    bool handleLayerPreviewEvent(QLabel* label, QEvent* event, const QImage& img, PreviewState& state);
    void initTempWorkspace();
    // 回收 temp/<PID> 中 owner 进程已不存在的目录（崩溃/强杀留下的）。
    void purgeStaleTempDirs(const QString& tempRoot);
    void cleanupTempImages(const QString& keepImagePath = QString());
    bool loadImageFromPath(const QString& filePath, bool alreadyInTemp = false);
    QString resolveCurrentTempImagePath() const;
    void syncArgsToJson();
    bool loadArgsFromJson(const QString& argsPath);
    bool saveProjectToBlg(const QString& blgPath);
    bool importProjectFromBlg(const QString& blgPath);
    void checkTempImageUpdated();

    QImage m_origin;
    // 生产层只保存最近一次全分辨率结果，低分辨率帧不得污染导出数据。
    QMap<QString, QImage> m_layers;
    // 预览层保存当前可见阶段，可随自适应预览、可选细化和原图逐级替换。
    QMap<QString, QImage> m_previewLayers;
    QVector<LEDStrip> m_ledStrips;
    QImage processedOrigin;
    QImage m_previewComposite;
    QImage m_backlitBackPreview;
    QImage m_backlitBackPreview3D;
    QImage m_backlitBackEmissive;
    // 双面艺术画 / 透光艺术画、普通丝印 / 彩色丝印、2D/3D、正/背面状态
    ArtMode m_artMode = ArtMode::Backlit;
    SilkMode m_silkMode = SilkMode::Normal;
    PreviewMode m_previewMode = PreviewMode::Mode2D;
    BoardSide m_previewSide = BoardSide::Front;
    SideDocument m_sides[2]; // 0=Front(Top), 1=Back(Bottom)
    bool m_suppressPreviewUpdate = false;
    bool m_3dDirty = true;
    int m_savedNormalFinishIndex = 0;
    // 记录生产层对应的渲染代次，导出前据此判断是否需要补做完整渲染。
    quint64 m_fullResolutionGeneration = 0;

    // 渲染输入缓存：拖动滑块时目标尺寸不变，复用同一张缩放图像，
    // 使下游基于 cacheKey 的缓存（EdgeSharpener/ImageProcessor）直接命中，
    // 避免每一帧都重新缩放并因此使缓存全部失效。
    quint64 m_cachedRenderOriginSourceKey = 0;
    QImage m_cachedRenderOrigin;

    QPoint m_pendingStart;
    bool m_isPlacing = false;
    bool m_isPanningPreview = false;
    QPoint m_lastPanPos;
    QPointF m_previewPan;
    double m_previewZoom = 1.0;

    QMap<QLabel*, QString> m_layerPreviewKeys;
    QMap<QLabel*, PreviewState> m_layerPreviewStates;

    Regions::Model m_regions;
    Regions::Tool m_regionTool = Regions::Tool::Select;
    Regions::Operation m_gestureOperation = Regions::Operation::New;
    bool m_regionEditing = false, m_regionUIReady = false, m_gestureActive = false;
    QScrollArea* m_controlScroll = nullptr;
    QObject* m_noWheelFilter = nullptr;
    bool m_controlWidthQueued = false;
    bool m_regionSelectPanning = false, m_regionSelectDragged = false, m_overlayQueued = false;
    QPoint m_regionPressPos;
    QPointer<QLabel> m_regionPressLabel;
    Qt::MouseButton m_regionStartButton = Qt::NoButton;
    QVector<QPointF> m_gesturePoints;
    QPainterPath m_gesturePath;
    QPointer<Regions::SelectionJob> m_regionJob;
    QPointer<Regions::AutoSegmentJob> m_autoSegmentJob;
    QPushButton* m_autoSegment = nullptr;
    QPushButton* m_autoMeshToggle = nullptr;
    QSlider *m_autoMinArea = nullptr, *m_autoHole = nullptr;
    QLabel *m_autoMinAreaLabel = nullptr, *m_autoHoleLabel = nullptr;
    std::unique_ptr<Regions::Snapshot> m_sliderBefore;
    QPointer<QSlider> m_historySlider;
    Regions::Parameters m_knownGlobals;
    std::array<QSlider*, Regions::ParameterCount> m_globalRegionSliders{{nullptr}};
    std::array<RegionSlider*, Regions::ParameterCount> m_localRegionSliders{{nullptr}};
    std::array<QWidget*, Regions::ParameterCount> m_localRegionRows{{nullptr}};
    QWidget *m_regionContent = nullptr, *m_localRegionGroup = nullptr;
    QWidget *m_regionBrushControls = nullptr, *m_regionWandControls = nullptr;
    QCheckBox *m_regionEnabled = nullptr, *m_regionHighlight = nullptr, *m_wandGlobal = nullptr;
    QListWidget* m_regionList = nullptr;
    QComboBox* m_regionOperation = nullptr;
    QSlider *m_regionBrushSize = nullptr, *m_wandTolerance = nullptr;
    QLabel* m_regionBusy = nullptr;
    QComboBox* m_regionToolCombo = nullptr;
    QPushButton *m_regionRename = nullptr, *m_regionDelete = nullptr, *m_regionReset = nullptr;
    QCheckBox *m_localEdgeOverride = nullptr, *m_localEdgeEnabled = nullptr, *m_localEdgeExcludeStroke = nullptr;
    QCheckBox *m_localEdgeUseMetal = nullptr, *m_localEdgeExposeMetal = nullptr;
    QComboBox* m_localEdgeMode = nullptr;
    QSpinBox *m_localEdgeWidth = nullptr, *m_localEdgeSmoothRadius = nullptr;
    QWidget *m_localEdgeDetail = nullptr, *m_localEdgeStrokeDetail = nullptr, *m_localEdgeWidthRow = nullptr;
    QCheckBox* m_meshExclude = nullptr;
    QCheckBox* m_meshEnabled = nullptr;
    QWidget* m_meshDetail = nullptr;
    QComboBox *m_meshShape = nullptr, *m_meshArrangement = nullptr, *m_meshPolarity = nullptr;
    QSlider *m_meshPitch = nullptr, *m_meshAngle = nullptr, *m_meshJitter = nullptr, *m_meshGrayMin = nullptr, *m_meshGrayMax = nullptr, *m_meshVariation = nullptr;
    QPushButton *m_regionCopy = nullptr, *m_regionUndo = nullptr, *m_regionRedo = nullptr;

    // UI 组件
    QLabel *l_copper, *l_mask, *l_silk, *l_bottom, *l_composite;
    QStackedWidget *m_previewStack = nullptr;
    Pcb3DPreviewWidget *m_pcb3dWidget = nullptr;
    QFrame *m_emptyPreviewPage = nullptr;
    QPushButton *m_btnEmptyImport = nullptr;
    QLabel *m_emptyImportHintLabel = nullptr;
    QPushButton *m_btnPreview2D = nullptr;
    QPushButton *m_btnPreview3D = nullptr;
    QPushButton *m_btnSideFront = nullptr;
    QPushButton *m_btnSideBack = nullptr;
    QPushButton *m_btn3DReset = nullptr;
    QPushButton *m_btn3DLighting = nullptr;
    QComboBox *combo_artMode = nullptr;
    QComboBox *combo_silkMode = nullptr;
    QPushButton *m_btnReplaceBackImage = nullptr;
    QLabel *m_artModeLabel = nullptr;
    QLabel *m_silkModeLabel = nullptr;
    QLabel *m_colorSilkEdgeHintLabel = nullptr;
    QLabel *m_activeSideBadgeLabel = nullptr;
    QSlider *s_silk, *s_gold, *s_trans, *s_ledRad;
    QComboBox *combo_maskColor; // 阻焊颜色选择
    QPushButton *btn_export;
    QPushButton *btn_exportEprj3 = nullptr;
    QAction *action_exportLayers = nullptr;
    QAction *action_exportEprj3 = nullptr;
    QComboBox *combo_surfaceFinish; // 表面处理：沉金 / 喷锡
    QCheckBox *check_lightEnable;
    QCheckBox *check_expandPreviews; // 控制右侧四个预览是否展开
    QGroupBox *group_edgeOperation;
    QCheckBox *check_edgeEnable;
    QRadioButton *radio_edgeStroke;
    QRadioButton *radio_edgeEnhance;
    QSlider *s_edgeThresh, *s_autoInvert, *s_edgeThreshMax;
    QSlider *s_edgeWidth = nullptr; // 金属描边线宽（像素）
    QSlider *s_autoSense;
    QSlider *s_copperDepth; // 敷铜层较深阈值
    QCheckBox *check_speckEnable = nullptr; // 清除细碎小点（按连通面积）
    QSlider *s_speckArea = nullptr; // 细碎小点面积阈值（像素）
    QCheckBox *check_edgeSpeckEnable = nullptr; // 清除细碎描边（按描边连通面积）
    QSlider *s_edgeSpeckArea = nullptr; // 细碎描边面积阈值（像素）
    QSlider *s_edgeSmooth = nullptr; // 曲线边缘：交界平滑强度（像素半径）
    QCheckBox *check_globalMesh = nullptr; // 全局网点开关
    QComboBox *combo_globalMeshShape = nullptr;
    QComboBox *combo_globalMeshArrangement = nullptr;
    QComboBox *combo_globalMeshPolarity = nullptr;
    QSlider *s_globalMeshPitch = nullptr;
    QSlider *s_globalMeshAngle = nullptr;
    QSlider *s_globalMeshJitter = nullptr;
    QSlider *s_globalMeshVariation = nullptr;
    QSlider *s_globalMeshGrayMin = nullptr;
    QSlider *s_globalMeshGrayMax = nullptr;
    Regions::Mesh globalMesh() const;
    QAction *action_mcpSettings = nullptr; // Option -> MCP 服务设置
    QAction *action_antialias = nullptr; // Option -> 抗锯齿显示（持久化，默认关）
    QAction *action_compatMode = nullptr; // Option -> 提高兼容性（丝印底下加阻焊，持久化，默认关）
    bool m_previewSmooth = false;
    bool m_compatMode = false;
    bool m_mcpEnabled = true;
    int m_mcpPort = 18765;

    // MCP 非阻塞嘉立创 EDA 3D 预览任务状态
    struct Jlc3DTaskState {
        QString state = QStringLiteral("idle"); // "idle" | "detecting" | "running" | "done" | "error"
        int percent = 0;
        QString stage;
        QString error;
        QString eprj3FilePath;
        QString cliMode;
        QString exePath;
        QString sessionId;
        bool cliFound = false;
        bool isColorSilk = false;
        bool silkSyncedIn3D = false;
        qint64 startedAtMs = 0;
        qint64 finishedAtMs = 0;
    };
    Jlc3DTaskState m_jlc3dTask;

    // MCP 非阻塞嘉立创 EDA 背光驱动板真实原理图+PCB 构建任务状态
    struct BacklightEdaTaskState {
        QString state = QStringLiteral("idle"); // "idle" | "detecting" | "running" | "done" | "error"
        int percent = 0;
        QString stage;
        QString error;
        QString exePath;
        QString sessionId;
        QString projectUuid;
        QString projectName;
        QString boardName;
        int schPlacedCount = 0;
        int pcbMovedCount = 0;
        bool importedToPcb = false;
        bool outlineCreated = false;
        int standoffHolesCreated = 0;
        QStringList missingDevices;
        QJsonArray livePcbComponents;
        qint64 startedAtMs = 0;
        qint64 finishedAtMs = 0;
    };
    BacklightEdaTaskState m_blEdaTask;
    QString m_lastExportedEprj3Path;
    QSlider *s_ledIntensity; // 灯光中心不透明度控制 (0-255)
    QCheckBox *check_showLEDOverlay; // 在主预览上叠加显示灯光与范围
    QCheckBox *check_bareSubstrateEnable;
    QRadioButton *radio_bareSubstrateGray;
    QRadioButton *radio_bareSubstrateColor;
    QSlider *s_bareSubstrateGrayA;
    QSlider *s_bareSubstrateGrayB;
    QSlider *s_bareSubstrateColorSimilarity;
    QCheckBox *check_useMetalEdge; // 在边缘操作中：使用金属勾线
    QCheckBox *check_exposeMetalEdge; // 裸露金属勾线（当使用金属时，是否在阻焊开窗以露出铜），默认勾选

    // 实验性：边缘滤波预处理，同时影响描边与边缘增强
    bool m_edgePrefilterEnabled = true;
    int m_edgePrefilterKernelSize = 5;
    double m_edgePrefilterSigma = 1.1;

    // Douglas-Peucker settings (experimental)
    bool m_dpEnabled = false;
    double m_dpTolerance = 1.0;
    int m_dpLineWidth = 2;
    int m_edgeCorner = 100; // 金属描边圆角百分比：100=圆角，0=直角

    // 工程临时工作区
    QString m_tempDirPath;
    QString m_tempImagePath;
    QString m_tempArgsPath;
    bool m_isApplyingArgs = false;
    // MCP/自动化调用期间抑制非致命模态提示，避免同步 handler 被 QMessageBox 阻塞整个服务。
    bool m_automationSuppressDialogs = false;
    // 自动化重入闸门：handler 内 processEvents 会派发其它 MCP 请求，嵌套执行会改写同一工程状态。
    bool m_automationInCall = false;
    // 测试探针结果（仅 PCBLG_TEST_NESTED_CALL 设置时填写），经 app_state.automation.nestedProbe 暴露。
    QJsonObject m_nestedProbe;
    QTimer *m_tempReloadTimer = nullptr;
    qint64 m_tempImageMTimeMs = -1;
    qint64 m_tempImageSize = -1;

    // 可折叠分组框：标题点击展开/收起（带动画）
    QMap<QGroupBox*, QWidget*> m_collapsibleGroups;       // 组框 -> 内容容器
    qint64 m_lastRenderMs = 0;                            // 最近一帧（全分辨率或预览）的渲染耗时
    QSplitter *m_mainSplitter = nullptr;                   // 预览区 / 参数区之间的可拖动分隔条
    QCheckBox *check_edgeSmooth = nullptr;                 // 曲线边缘分组开关（隐藏，展开=启用）
    int m_renderBackendIndex = 0;                          // 渲染后端：0=自动 1=仅CPU 2=GPU
    QVector<QAction *> m_renderBackendActions;             // 顶部「性能 → 渲染后端」菜单项
    void applyRenderBackend(int index);
    QMap<QGroupBox*, QCheckBox*> m_groupToggleCheckbox;   // 组框 -> 主开关（标题点击等价于点开关）
    QMap<QWidget*, QPropertyAnimation*> m_collapseAnims;  // 进行中的折叠动画
    QMenu *m_scaleMenu = nullptr;                         // 界面缩放菜单（重置设置后同步勾选态）
    QMenu *m_languageMenu = nullptr;                      // Option -> 语言切换菜单
    QAction *m_langZhAction = nullptr;
    QAction *m_langEnAction = nullptr;

    // 需要实时随语言切换更新文案的界面控件指针
    QWidget *m_leftPanelWidget = nullptr;
    QWidget *m_previewToolbarWidget = nullptr;
    QLabel *m_previewHintLabel = nullptr;
    QLabel *m_ctrlTitleLabel = nullptr;
    QLabel *m_surfaceFinishLabel = nullptr;
    QLabel *m_maskColorLabel = nullptr;
    QLabel *m_globalMeshShapeLabel = nullptr;
    QLabel *m_globalMeshArrangementLabel = nullptr;
    QLabel *m_globalMeshPolarityLabel = nullptr;
    QLabel *m_layerTitleLabels[4] = {nullptr, nullptr, nullptr, nullptr};
    QGroupBox *m_groupBasic = nullptr;
    QGroupBox *m_groupBoardShape = nullptr;
    QPushButton *m_btnEditCrop = nullptr;
    QWidget *m_holeDetailWidget = nullptr;
    QSlider *s_cornerRadius = nullptr;
    QCheckBox *check_holeEnable = nullptr;
    QLabel *m_holeShapeLabel = nullptr;
    QComboBox *combo_holeShape = nullptr;
    QLabel *m_holePresetLabel = nullptr;
    QComboBox *combo_holePreset = nullptr;
    QSlider *s_holePosX = nullptr;
    QSlider *s_holePosY = nullptr;
    QSlider *s_holeDiameter = nullptr;
    QSlider *s_holeSlotLength = nullptr;
    QCheckBox *check_holeExternalTab = nullptr;
    QCheckBox *check_holeMetalRing = nullptr;
    QSlider *s_holeRingWidth = nullptr;
    QGroupBox *m_groupSpeck = nullptr;
    QGroupBox *m_groupEdgeSpeck = nullptr;
    QGroupBox *m_groupGlobalMesh = nullptr;
    QGroupBox *m_groupLight = nullptr;
    QGroupBox *m_groupBacklightAssembly = nullptr;
    QCheckBox *check_blAssemblyEnable = nullptr;
    QCheckBox *check_blShow3DDriver = nullptr;
    QCheckBox *check_blLinkRadius = nullptr;
    QLabel *m_blStandoffSpecLabel = nullptr;
    QComboBox *combo_blStandoffSpec = nullptr;
    QLabel *m_blStandoffCountLabel = nullptr;
    QComboBox *combo_blStandoffCount = nullptr;
    QSlider *s_blStandoffHeight = nullptr;
    QLabel *m_blDriverMaskLabel = nullptr;
    QComboBox *combo_blDriverMaskColor = nullptr;
    QLabel *m_blLightSourceLabel = nullptr;
    QComboBox *combo_blLightSource = nullptr;
    QLabel *m_blSmdPkgLabel = nullptr;
    QComboBox *combo_blSmdPackage = nullptr;
    QWidget *m_blFilamentRow = nullptr;
    QCheckBox *check_blFil26 = nullptr;
    QCheckBox *check_blFil38 = nullptr;
    QCheckBox *check_blFil53 = nullptr;
    QLabel *m_blFixedColorLabel = nullptr;
    QComboBox *combo_blFixedColor = nullptr;
    QWidget *m_lightLegacyAutoRow = nullptr;
    QLabel *m_lightManagedHintLabel = nullptr;
    QSlider *s_blLedCount = nullptr;
    QPushButton *m_btnBlAutoLayout = nullptr;
    QPushButton *m_btnBlSimulate = nullptr;
    QPointer<QDialog> m_backlightSimDialog;
    QLabel *m_blPowerModeLabel = nullptr;
    QComboBox *combo_blPowerMode = nullptr;
    QWidget *m_blBatteryPanel = nullptr;
    QLabel *m_blChargerIcLabel = nullptr;
    QComboBox *combo_blChargerIc = nullptr;
    QLabel *m_blBatteryConnLabel = nullptr;
    QComboBox *combo_blBatteryConn = nullptr;
    QCheckBox *check_blBatProt = nullptr;
    QLabel *m_blControlModeLabel = nullptr;
    QComboBox *combo_blControlMode = nullptr;
    QWidget *m_blDimmerPanel = nullptr;
    QLabel *m_blDimmerIcLabel = nullptr;
    QComboBox *combo_blDimmerIc = nullptr;
    QLabel *m_blPassivePkgLabel = nullptr;
    QComboBox *combo_blPassivePkg = nullptr;
    QLabel *m_blUsbEdgeLabel = nullptr;
    QComboBox *combo_blUsbEdge = nullptr;
    QSlider *s_blUsbPos = nullptr;
    QWidget *m_blCtrlPosPanel = nullptr;
    QLabel *m_blCtrlEdgeLabel = nullptr;
    QComboBox *combo_blCtrlEdge = nullptr;
    QSlider *s_blCtrlPos = nullptr;
    QLabel *m_blPanelizeLabel = nullptr;
    QComboBox *combo_blPanelize = nullptr;
    QLabel *m_blSummaryLabel = nullptr;

    BacklightAssemblyConfig currentBacklightAssembly() const;
    void applyBacklightAssemblyToUI(const BacklightAssemblyConfig& cfg);
    void updateBacklightAssemblyControlState();
    void refreshBacklightElectricalSummary();
    void openBacklightSimDialog();
    QJsonObject buildBacklightAssemblyStateJson() const;
    QGroupBox *m_groupBareSubstrate = nullptr;
    QGroupBox *m_groupEdgeSmooth = nullptr;
    QGroupBox *m_groupActions = nullptr;
    QGroupBox *m_regionGroup = nullptr;
    QPushButton *m_btnAutoLed = nullptr;
    QPushButton *m_btnImport = nullptr;
    QLabel *m_autoLabel = nullptr;
    QLabel *m_brushSizeLabel = nullptr;
    QLabel *m_wandToleranceLabel = nullptr;
    QLabel *m_localEdgeModeLabel = nullptr;
    QLabel *m_localEdgeWidthLabel = nullptr;
    QLabel *m_localEdgeSmoothLabel = nullptr;
    QLabel *m_meshHintLabel = nullptr;
    QLabel *m_meshShapeLabel = nullptr;
    QLabel *m_meshArrangementLabel = nullptr;
    QLabel *m_meshPolarityLabel = nullptr;
    QMenu *m_fileMenu = nullptr;
    QMenu *m_optionMenu = nullptr;
    QMenu *m_edgeMenu = nullptr;
    QMenu *m_experimentalMenu = nullptr;
    QMenu *m_perfMenu = nullptr;
    QMenu *m_backendMenu = nullptr;
    QAction *m_importImageAction = nullptr;
    QAction *m_editCropAction = nullptr;
    QAction *m_saveProjectAction = nullptr;
    QAction *m_importProjectAction = nullptr;
    QAction *m_paintLiveAction = nullptr;
    QAction *m_strokeAdvancedAction = nullptr;
    QAction *m_filterPreprocessAction = nullptr;
    QAction *m_dpAction = nullptr;
    QAction *m_gpuInfoAction = nullptr;
    QAction *m_threadInfoAction = nullptr;
    QAction *m_colorAction = nullptr;
    QAction *m_3dLightingAction = nullptr;
    QPointer<QDialog> m_3dLightingDialog;
    QMenu *m_tutorialMenu = nullptr;
    QAction *m_tutorialAction = nullptr;
    QAction *m_tutorialColorDoubleAction = nullptr;
    QAction *m_welcomeAction = nullptr;
    QAction *m_resetAction = nullptr;
    TutorialGuideController *m_tutorial = nullptr;
    TutorialTrack m_tutorialTrack = TutorialTrack::BasicBacklit;
    bool m_firstShowHandled = false;
    bool m_tutorialLockBasicMode = false;
    struct TutorialProgress {
        bool visited3D = false;
        bool adjusted3DCamera = false;
        bool changedMaskColor = false;
        bool changedSurfaceFinish = false;
        bool tunedGold = false;
        bool tunedSilk = false;
        bool tunedTrans = false;
        bool visitedBackForTrans = false;
        bool tunedTransOnBack = false;
        bool tunedCopperDepth = false;
        bool tunedEdgeStrong = false;
        bool tunedEdgeWeak = false;
        bool tunedCornerRadius = false;
        bool toggledKeyhole = false;
        bool tunedGoldSide[2] = {false, false};
        bool tunedEdgeStrongSide[2] = {false, false};
        bool tunedEdgeWeakSide[2] = {false, false};
        bool tunedCopperDepthSide[2] = {false, false};
        bool rotated3DAfterEdge = false;
        bool rotated3DAfterEdgeSide[2] = {false, false};
        bool changedHolePreset = false;
        int initialHolePreset = 0;
        bool appliedDarkRoomPreset = false;
    } m_tut;
    QVector<QSlider*> m_registeredSliders;

    // 导入时确定的真实物理板尺寸（mm）与可选 DXF 自定义外轮廓（归一化正面坐标）
    double m_boardPhysicalWidthMm = 0.0;
    double m_boardPhysicalHeightMm = 0.0;
    QVector<QPointF> m_boardCustomOutlineNorm;
    QString m_boardDxfPath;

    // 子模块实例
    ImageProcessor m_imageProcessor;
    EdgeSharpener m_edgeSharpener;
    LEDLayoutEngine m_ledLayoutEngine;
    LayerGenerator m_layerGenerator;
    // 调度器只负责代次和阶段顺序，实际图像处理仍由主窗口同步执行。
    ProgressiveRenderController m_progressiveRenderController;
};

#endif
