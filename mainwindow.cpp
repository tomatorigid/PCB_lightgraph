#include "mainwindow.h"
#include "regionslider.h"
#include "progressiverenderutils.h"
#include "speckfilter.h"
#include "edgesmoother.h"
#include <tuple>
#include <algorithm>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QFileDialog>
#include <QMessageBox>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QRadioButton>
#include <QButtonGroup>
#include <QPainter>
#include <QFile>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImageReader>
#include <QMenuBar>
#include <QMenu>
#include <QAction>
#include <QActionGroup>
#include <QThread>
#include <QDialog>
#include <QDialogButtonBox>
#include <QSlider>
#include <QLabel>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QKeyEvent>
#include <QSignalBlocker>
#include <QGroupBox>
#include <QDir>
#include <QDirIterator>
#include <QCoreApplication>
#include <QApplication>
#include <QTimer>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QProcess>
#include <QIcon>
#include <QPropertyAnimation>
#include <QEasingCurve>
#include <QStyleOptionGroupBox>
#include <QSettings>
#include <QDesktopServices>
#include <QUrl>
#include <QPixmap>
#include <QScrollArea>
#include <QSplitter>
#include <QScroller>
#include <QColorDialog>
#include <QStatusBar>
#include <cmath>
#include <QDebug>
#include <QSet>
#include <QUuid>

namespace {
static QRectF calcPreviewRect(const QSize& labelSize, const QSize& imageSize, double zoom, const QPointF& pan) {
    if (!labelSize.isValid() || !imageSize.isValid() || imageSize.isEmpty()) return QRectF();

    const double sx = static_cast<double>(labelSize.width()) / imageSize.width();
    const double sy = static_cast<double>(labelSize.height()) / imageSize.height();
    const double fit = qMin(sx, sy);
    const double drawW = imageSize.width() * fit * zoom;
    const double drawH = imageSize.height() * fit * zoom;
    const double x = (labelSize.width() - drawW) * 0.5 + pan.x();
    const double y = (labelSize.height() - drawH) * 0.5 + pan.y();
    return QRectF(x, y, drawW, drawH);
}



// 统一获取导入图片的默认像素上限（可在一个地方调整）
static qint64 getMaxImportPixels() {
    return 16000000LL;
}

static QSize scaleDownToPixelLimit(const QSize& src, qint64 maxPixels) {
    if (!src.isValid() || src.isEmpty() || maxPixels <= 0) return QSize();

    const qint64 srcPixels = static_cast<qint64>(src.width()) * static_cast<qint64>(src.height());
    if (srcPixels < maxPixels) return src;

    // 目标：按比例缩小到“像素数低于 maxPixels 的最大可能值”
    const double scale = std::sqrt(static_cast<double>(maxPixels - 1) / static_cast<double>(srcPixels));
    int w = qMax(1, static_cast<int>(std::floor(src.width() * scale)));
    int h = qMax(1, static_cast<int>(std::floor(src.height() * scale)));

    // 保险校验：如果因为取整导致仍然超限，则继续微调到低于阈值
    while (static_cast<qint64>(w) * static_cast<qint64>(h) >= maxPixels && (w > 1 || h > 1)) {
        if (w >= h && w > 1) --w;
        else if (h > 1) --h;
        else break;
    }

    return QSize(w, h);
}

// 根据文件头二进制判断图片真实格式，返回常见小写扩展名（例如 "png", "jpg", "gif", "bmp", "webp"），无法判断时返回空串
static QString detectImageExtensionFromContent(const QString &filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return QString();
    QByteArray hdr = f.read(16);
    f.close();

    if (hdr.size() >= 8 && hdr.startsWith("\x89PNG\r\n\x1A\n")) return QStringLiteral("png");
    if (hdr.size() >= 3 && (uchar)hdr[0] == 0xFF && (uchar)hdr[1] == 0xD8 && (uchar)hdr[2] == 0xFF) return QStringLiteral("jpg");
    if (hdr.startsWith("GIF87a") || hdr.startsWith("GIF89a")) return QStringLiteral("gif");
    if (hdr.size() >= 2 && hdr[0] == 'B' && hdr[1] == 'M') return QStringLiteral("bmp");
    if (hdr.size() >= 12 && hdr.startsWith("RIFF") && hdr.mid(8,4) == "WEBP") return QStringLiteral("webp");
    return QString();
}

static bool isSupportedImageExtension(const QString& extLower) {
    return extLower == "png" || extLower == "jpg" || extLower == "jpeg" || extLower == "bmp" || extLower == "gif" || extLower == "webp";
}

static QString psSingleQuoted(const QString& value) {
    QString escaped = value;
    escaped.replace("'", "''");
    return QString("'%1'").arg(escaped);
}

static qint64 fileStampMs(const QFileInfo& fi) {
    return fi.exists() ? fi.lastModified().toMSecsSinceEpoch() : -1;
}

static QBoxLayout* findOwnerBoxLayout(QLayout* root, QWidget* target) {
    if (!root || !target) return nullptr;
    for (int i = 0; i < root->count(); ++i) {
        QLayoutItem* item = root->itemAt(i);
        if (item->widget() == target) return qobject_cast<QBoxLayout*>(root);
        if (QLayout* child = item->layout()) {
            if (QBoxLayout* found = findOwnerBoxLayout(child, target)) return found;
        }
    }
    return nullptr;
}
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    // 先从 QSettings 初始化当前语言，确保 setupUI 首次构建即使用保存的语言。
    (void)AppLang::current();
    setupUI();
    setupAutomation();
    // 每个阶段完成后再通知调度器，保证自适应预览、可选细化和原图逐帧显示。
    connect(
        &m_progressiveRenderController,
        &ProgressiveRenderController::renderRequested,
        this,
        [this](const QSize& targetSize, quint64 generation, bool authoritative) {
            renderAtSize(targetSize, generation, authoritative);
            m_progressiveRenderController.renderFinished(generation);
        });
    initTempWorkspace();
    syncArgsToJson();

    m_tempReloadTimer = new QTimer(this);
    connect(m_tempReloadTimer, &QTimer::timeout, this, &MainWindow::checkTempImageUpdated);
    m_tempReloadTimer->start(1200);

    setWindowTitle("PCB_lightgraph v1.7.0");
    // 运行时窗口图标：使用随程序打包的圆角 logo（多尺寸 ICO 资源）
    setWindowIcon(QIcon(QStringLiteral(":/icons/logo.ico")));

    // 加载本地自定义色值（QSettings 持久化，与 .pcblg 工程无关）
    QSettings s;
    ImageProcessor::setCustomEnigColor(s.value(QStringLiteral("colors/enig"), ImageProcessor::getCustomEnigColor()).value<QColor>());
    ImageProcessor::setCustomOspColor(s.value(QStringLiteral("colors/osp"), ImageProcessor::getCustomOspColor()).value<QColor>());
    ImageProcessor::setCustomHaslColor(s.value(QStringLiteral("colors/hasl"), ImageProcessor::getCustomHaslColor()).value<QColor>());
    ImageProcessor::setCustomBareSubstrateColor(s.value(QStringLiteral("colors/bare"), ImageProcessor::getCustomBareSubstrateColor()).value<QColor>());
    // 阻焊层五色
    ImageProcessor::setCustomMaskBlueColor(s.value(QStringLiteral("colors/maskBlue"), ImageProcessor::getCustomMaskBlueColor()).value<QColor>());
    ImageProcessor::setCustomMaskBlackColor(s.value(QStringLiteral("colors/maskBlack"), ImageProcessor::getCustomMaskBlackColor()).value<QColor>());
    ImageProcessor::setCustomMaskRedColor(s.value(QStringLiteral("colors/maskRed"), ImageProcessor::getCustomMaskRedColor()).value<QColor>());
    ImageProcessor::setCustomMaskGreenColor(s.value(QStringLiteral("colors/maskGreen"), ImageProcessor::getCustomMaskGreenColor()).value<QColor>());
    ImageProcessor::setCustomMaskWhiteColor(s.value(QStringLiteral("colors/maskWhite"), ImageProcessor::getCustomMaskWhiteColor()).value<QColor>());
    ImageProcessor::setCustomMaskYellowColor(s.value(QStringLiteral("colors/maskYellow"), ImageProcessor::getCustomMaskYellowColor()).value<QColor>());
    ImageProcessor::setCustomMaskPurpleColor(s.value(QStringLiteral("colors/maskPurple"), ImageProcessor::getCustomMaskPurpleColor()).value<QColor>());
}

MainWindow::~MainWindow() {
    // 记住预览区/参数区的分隔位置，下次启动沿用。
    if (m_mainSplitter) QSettings().setValue(QStringLiteral("ui/mainSplitter"), m_mainSplitter->saveState());
    cancelRegionGesture();
    if (m_tempReloadTimer) m_tempReloadTimer->stop();
    cleanupTempImages();
    // 改动：退出时删除本实例专属的临时目录（temp/<PID>/）。
    // 原因：临时目录已按进程隔离，若不清理会残留孤儿目录；
    // 目的：保证每次退出后只留下干净的 temp 根目录，不互相干扰其他实例。
    if (!m_tempDirPath.isEmpty()) {
        QDir(m_tempDirPath).removeRecursively();
    }
}

void MainWindow::setupUI() {
    QWidget *central = new QWidget;
    QHBoxLayout *mainLayout = new QHBoxLayout(central);

    // --- 左侧：动态效果预览 ---
    QVBoxLayout *leftLayout = new QVBoxLayout;

    l_composite = new QLabel("请导入图片...");
    l_composite->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    l_composite->setMinimumSize(400, 400); // 设置保底尺寸
    l_composite->setAlignment(Qt::AlignCenter); // 关键：居中显示，方便计算偏移
    // Fluent 深色卡片样式（内联 QSS 会覆盖 QStyle 绘制，仅对纯容器控件使用）
    l_composite->setStyleSheet("QLabel { background-color: #232323; border-radius: 10px; }");
    l_composite->installEventFilter(this);

    m_previewHintLabel = new QLabel;
    leftLayout->addWidget(m_previewHintLabel);
    leftLayout->addWidget(l_composite, 5); // 权重分配

    // --- 中间：控制台 ---
    QVBoxLayout *ctrl = new QVBoxLayout;
    ctrl->setContentsMargins(10, 10, 10, 10);
    ctrl->setSpacing(10);

    m_ctrlTitleLabel = new QLabel;
    ctrl->addWidget(m_ctrlTitleLabel);

    QGroupBox *group_basic = new QGroupBox;
    m_groupBasic = group_basic;
    // 内容包进容器，便于整块收起/展开动画
    QWidget *basicContent = new QWidget(group_basic);
    QVBoxLayout *basicContentLayout = new QVBoxLayout(basicContent);
    basicContentLayout->setContentsMargins(0, 0, 0, 0);
    QVBoxLayout *basicLayout = new QVBoxLayout(group_basic);
    basicLayout->setContentsMargins(9, 4, 9, 9);
    basicLayout->addWidget(basicContent);
    combo_surfaceFinish = new QComboBox();
    combo_surfaceFinish->addItem(QStringLiteral("沉金 (金黄色)"), QStringLiteral("沉金 (金黄色)"));
    combo_surfaceFinish->addItem(QStringLiteral("喷锡 (银色)"), QStringLiteral("喷锡 (银色)"));
    combo_surfaceFinish->addItem(QStringLiteral("OSP (玫瑰金)"), QStringLiteral("OSP (玫瑰金)"));
    // 当表面处理变更时，除了更新处理外，还要确保边缘面板的金属勾线状态被正确同步
    connect(combo_surfaceFinish, QOverload<int>::of(&QComboBox::currentIndexChanged), [=](int){
        if (check_useMetalEdge && s_autoInvert) s_autoInvert->setEnabled(!check_useMetalEdge->isChecked());
        updateProcess();
    });
    m_surfaceFinishLabel = new QLabel;
    basicContentLayout->addWidget(m_surfaceFinishLabel);
    basicContentLayout->addWidget(combo_surfaceFinish);
    m_enigRatioLabel = new QLabel;
    m_enigRatioLabel->setObjectName(QStringLiteral("enigRatio"));
    leftLayout->addWidget(m_enigRatioLabel);
    connect(combo_surfaceFinish, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        m_enigRatioLabel->setVisible(currentSurfaceFinishKey().contains(QStringLiteral("沉金")));
    });

    combo_maskColor = new QComboBox();
    for (const QString& colorKey : {QStringLiteral("蓝色"), QStringLiteral("黑色"), QStringLiteral("红色"),
                                    QStringLiteral("绿色"), QStringLiteral("白色"), QStringLiteral("黄色"), QStringLiteral("紫色")}) {
        combo_maskColor->addItem(colorKey, colorKey);
    }
    connect(combo_maskColor, SIGNAL(currentIndexChanged(int)), this, SLOT(updateProcess()));
    m_maskColorLabel = new QLabel;
    basicContentLayout->addWidget(m_maskColorLabel);
    basicContentLayout->addWidget(combo_maskColor);

    s_gold   = createSlider("金色/银色判定", -1, Regions::NoMetalThreshold, 45, basicContentLayout);
    s_silk   = createSlider("丝印阈值", -1, Regions::SilkDisableThreshold, 180, basicContentLayout);
    s_trans  = createSlider("基材透光阈值", 0, 255, 120, basicContentLayout);
    s_copperDepth = createSlider("敷铜层较深阈值", -1, Regions::CopperDisableThreshold, 150, basicContentLayout);
    // 细碎小点：独立可折叠分组（展开 = 启用，收起 = 关闭）
    QGroupBox *group_speck = new QGroupBox;
    m_groupSpeck = group_speck;
    QVBoxLayout *speckGroupLayout = new QVBoxLayout(group_speck);
    speckGroupLayout->setContentsMargins(9, 4, 9, 9);
    check_speckEnable = new QCheckBox(group_speck);
    check_speckEnable->setObjectName(QStringLiteral("speckEnable"));
    check_speckEnable->hide(); // 功能开关已并入分组展开状态：展开=启用，收起=关闭
    QWidget *speckDetailWidget = new QWidget(group_speck);
    QVBoxLayout *speckDetailLayout = new QVBoxLayout(speckDetailWidget);
    speckDetailLayout->setContentsMargins(0, 0, 0, 0);
    s_speckArea = createSlider(QStringLiteral("细碎小点面积 (像素)"), 0, 200, 0, speckDetailLayout);
    speckGroupLayout->addWidget(speckDetailWidget);
    ctrl->addWidget(group_speck);
    m_collapsibleGroups.insert(group_speck, speckDetailWidget);
    m_groupToggleCheckbox.insert(group_speck, check_speckEnable);
    group_speck->installEventFilter(this);
    speckDetailWidget->setMaximumHeight(0);
    speckDetailWidget->hide();
    connect(check_speckEnable, &QCheckBox::toggled, this, [this, speckDetailWidget](bool enabled) {
        toggleContent(speckDetailWidget, enabled);
        if (s_speckArea) s_speckArea->setEnabled(enabled);
        if (!m_origin.isNull() && !m_isApplyingArgs) updateProcess();
    });

    // 全局网点：独立可折叠分组（展开 = 启用，收起 = 关闭）
    QGroupBox *group_globalMesh = new QGroupBox;
    m_groupGlobalMesh = group_globalMesh;
    QVBoxLayout *globalMeshGroupLayout = new QVBoxLayout(group_globalMesh);
    globalMeshGroupLayout->setContentsMargins(9, 4, 9, 9);
    check_globalMesh = new QCheckBox(group_globalMesh);
    check_globalMesh->setObjectName(QStringLiteral("globalMeshEnable"));
    check_globalMesh->hide(); // 功能开关已并入分组展开状态：展开=启用，收起=关闭
    QWidget *meshDetailWidget = new QWidget(group_globalMesh);
    QVBoxLayout *meshGlobalLayout = new QVBoxLayout(meshDetailWidget);
    meshGlobalLayout->setContentsMargins(0, 0, 0, 0);
    combo_globalMeshShape = new QComboBox;
    combo_globalMeshShape->addItems({QStringLiteral("圆形孔洞"), QStringLiteral("方形孔洞"), QStringLiteral("不规则圆点"), QStringLiteral("不规则方块")});
    combo_globalMeshArrangement = new QComboBox;
    combo_globalMeshArrangement->addItems({QStringLiteral("自适应灰度"), QStringLiteral("网格排列"), QStringLiteral("交错排列"), QStringLiteral("散乱排列")});
    combo_globalMeshPolarity = new QComboBox;
    combo_globalMeshPolarity->addItems({QStringLiteral("越亮越实心"), QStringLiteral("反转：越亮越透")});
    m_globalMeshShapeLabel = new QLabel;
    meshGlobalLayout->addWidget(m_globalMeshShapeLabel);
    meshGlobalLayout->addWidget(combo_globalMeshShape);
    m_globalMeshArrangementLabel = new QLabel;
    meshGlobalLayout->addWidget(m_globalMeshArrangementLabel);
    meshGlobalLayout->addWidget(combo_globalMeshArrangement);
    m_globalMeshPolarityLabel = new QLabel;
    meshGlobalLayout->addWidget(m_globalMeshPolarityLabel);
    meshGlobalLayout->addWidget(combo_globalMeshPolarity);
    s_globalMeshPitch = createSlider(QStringLiteral("网孔间距 (像素)"), 2, 40, 8, meshGlobalLayout);
    s_globalMeshAngle = createSlider(QStringLiteral("排列角度"), 0, 90, 0, meshGlobalLayout);
    s_globalMeshJitter = createSlider(QStringLiteral("抖动灰度 (曝光 -100..+100)"), -100, 100, 0, meshGlobalLayout);
    s_globalMeshGrayMin = createSlider(QStringLiteral("灰度下限 (%)"), 0, 100, 0, meshGlobalLayout);
    s_globalMeshGrayMax = createSlider(QStringLiteral("灰度上限 (%)"), 0, 100, 100, meshGlobalLayout);
    s_globalMeshVariation = createSlider(QStringLiteral("斑点起伏 (大小不均)"), 0, 100, 0, meshGlobalLayout);
    globalMeshGroupLayout->addWidget(meshDetailWidget);
    ctrl->addWidget(group_globalMesh);
    m_collapsibleGroups.insert(group_globalMesh, meshDetailWidget);
    m_groupToggleCheckbox.insert(group_globalMesh, check_globalMesh);
    group_globalMesh->installEventFilter(this);
    meshDetailWidget->setMaximumHeight(0);
    meshDetailWidget->hide();
    connect(check_globalMesh, &QCheckBox::toggled, this, [this, meshDetailWidget](bool enabled) {
        toggleContent(meshDetailWidget, enabled);
        if (!m_origin.isNull() && !m_isApplyingArgs) updateProcess();
    });
    // 下拉框不会自动触发重算，这里显式接上（形状/排列/极性）。
    for (QComboBox* meshCombo : {combo_globalMeshShape, combo_globalMeshArrangement, combo_globalMeshPolarity})
        connect(meshCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            if (!m_isApplyingArgs && !m_origin.isNull()) updateProcess();
        });

    ctrl->addWidget(group_basic);
    m_collapsibleGroups.insert(group_basic, basicContent);
    group_basic->installEventFilter(this);

    // 渲染后端：设置入口在顶部「性能」菜单（QAction，可被自动化 id 驱动）。
    {
        QSettings renderSettings;
        applyRenderBackend(qBound(0, renderSettings.value(QStringLiteral("render/backend"), 0).toInt(), 2));
    }

    QGroupBox *group_light = new QGroupBox;
    m_groupLight = group_light;
    QVBoxLayout *lightLayout = new QVBoxLayout(group_light);
    check_lightEnable = new QCheckBox(group_light);
    check_lightEnable->setChecked(false);
    check_lightEnable->hide(); // 功能开关已并入分组展开状态：展开=启用，收起=关闭

    QWidget *lightDetailWidget = new QWidget(group_light);
    QVBoxLayout *lightDetailLayout = new QVBoxLayout(lightDetailWidget);
    lightDetailLayout->setContentsMargins(0, 0, 0, 0);

    check_showLEDOverlay = new QCheckBox;
    connect(check_showLEDOverlay, &QCheckBox::toggled, [=](bool){ updateProcess(); });
    lightDetailLayout->addWidget(check_showLEDOverlay);

    s_autoSense = createSlider("自动布灯敏感度(0关)", 0, 10, 1, lightDetailLayout);
    m_btnAutoLed = new QPushButton;
    connect(m_btnAutoLed, &QPushButton::clicked, this, &MainWindow::autoSuggestLEDs);
    lightDetailLayout->addWidget(m_btnAutoLed);

    s_ledRad = createSlider("灯光散射半径", 20, 500, 150, lightDetailLayout);
    s_ledIntensity = createSlider("灯光中心不透明度", 0, 255, 200, lightDetailLayout);
    lightLayout->addWidget(lightDetailWidget);
    ctrl->addWidget(group_light);

    auto updateLightDetailState = [=]() {
        toggleContent(lightDetailWidget, check_lightEnable->isChecked());
    };
    connect(check_lightEnable, &QCheckBox::toggled, [=](bool){
        updateLightDetailState();
        updateProcess();
    });
    // 初始状态：直接收起（不播动画）
    lightDetailWidget->setMaximumHeight(0);
    lightDetailWidget->hide();
    m_collapsibleGroups.insert(group_light, lightDetailWidget);
    m_groupToggleCheckbox.insert(group_light, check_lightEnable);
    group_light->installEventFilter(this);

    QGroupBox *group_bareSubstrate = new QGroupBox;
    m_groupBareSubstrate = group_bareSubstrate;
    QVBoxLayout *bareGroupLayout = new QVBoxLayout(group_bareSubstrate);
    check_bareSubstrateEnable = new QCheckBox(group_bareSubstrate);
    check_bareSubstrateEnable->hide(); // 功能开关已并入分组展开状态：展开=启用，收起=关闭

    QWidget *bareDetailWidget = new QWidget(group_bareSubstrate);
    QVBoxLayout *bareDetailLayout = new QVBoxLayout(bareDetailWidget);
    bareDetailLayout->setContentsMargins(0, 0, 0, 0);

    QButtonGroup *bareSubstrateModeGroup = new QButtonGroup(central);
    bareSubstrateModeGroup->setExclusive(true);
    radio_bareSubstrateGray = new QRadioButton("1. 绑定层次（用灰度判断）");
    radio_bareSubstrateColor = new QRadioButton("2. 绑定颜色（与基材色相似）");
    bareSubstrateModeGroup->addButton(radio_bareSubstrateGray);
    bareSubstrateModeGroup->addButton(radio_bareSubstrateColor);
    radio_bareSubstrateGray->setChecked(true);

    QVBoxLayout *grayModeLayout = new QVBoxLayout;
    grayModeLayout->setContentsMargins(0, 0, 0, 0);
    grayModeLayout->addWidget(radio_bareSubstrateGray);
    s_bareSubstrateGrayA = createSlider("灰度下限A (%)", 0, 100, 20, grayModeLayout);
    s_bareSubstrateGrayB = createSlider("灰度上限B (%)", 0, 100, 65, grayModeLayout);

    QVBoxLayout *colorModeLayout = new QVBoxLayout;
    colorModeLayout->setContentsMargins(0, 0, 0, 0);
    colorModeLayout->addWidget(radio_bareSubstrateColor);
    s_bareSubstrateColorSimilarity = createSlider("颜色相似度C (%)", 0, 100, 80, colorModeLayout);

    bareDetailLayout->addLayout(grayModeLayout);
    bareDetailLayout->addLayout(colorModeLayout);
    bareGroupLayout->addWidget(bareDetailWidget);
    ctrl->addWidget(group_bareSubstrate);

    auto updateBareSubstrateControlState = [=]() {
        const bool masterEnabled = check_bareSubstrateEnable->isChecked();
        const bool grayMode = radio_bareSubstrateGray->isChecked();

        toggleContent(bareDetailWidget, masterEnabled);

        radio_bareSubstrateGray->setEnabled(masterEnabled);
        radio_bareSubstrateColor->setEnabled(masterEnabled);
        s_bareSubstrateGrayA->setEnabled(masterEnabled && grayMode);
        s_bareSubstrateGrayB->setEnabled(masterEnabled && grayMode);
        s_bareSubstrateColorSimilarity->setEnabled(masterEnabled && !grayMode);
    };

    connect(check_bareSubstrateEnable, &QCheckBox::toggled, [=](bool){
        updateBareSubstrateControlState();
        updateProcess();
    });
    connect(radio_bareSubstrateGray, &QRadioButton::toggled, [=](bool){
        updateBareSubstrateControlState();
        updateProcess();
    });
    connect(radio_bareSubstrateColor, &QRadioButton::toggled, [=](bool){
        updateBareSubstrateControlState();
        updateProcess();
    });
    // 初始状态：直接收起（不播动画）
    bareDetailWidget->setMaximumHeight(0);
    bareDetailWidget->hide();
    m_collapsibleGroups.insert(group_bareSubstrate, bareDetailWidget);
    m_groupToggleCheckbox.insert(group_bareSubstrate, check_bareSubstrateEnable);
    group_bareSubstrate->installEventFilter(this);
    updateBareSubstrateControlState();

    group_edgeOperation = new QGroupBox("边缘操作");
    group_edgeOperation->setObjectName("groupEdgeOperation");
    QVBoxLayout *edgeOpLayout = new QVBoxLayout(group_edgeOperation);
    edgeOpLayout->setContentsMargins(8, 8, 8, 8);
    edgeOpLayout->setSpacing(6);

    check_edgeEnable = new QCheckBox(group_edgeOperation);
    check_edgeEnable->setChecked(false);
    check_edgeEnable->hide(); // 默认收起即关闭；点击分组标题切换启用状态

    QWidget *edgeDetailWidget = new QWidget(group_edgeOperation);
    QVBoxLayout *edgeDetailLayout = new QVBoxLayout(edgeDetailWidget);
    edgeDetailLayout->setContentsMargins(0, 0, 0, 0);

    QButtonGroup *edgeModeGroup = new QButtonGroup(group_edgeOperation);
    edgeModeGroup->setExclusive(true);
    radio_edgeStroke = new QRadioButton("描边");
    radio_edgeEnhance = new QRadioButton("边缘增强");
    edgeModeGroup->addButton(radio_edgeStroke);
    edgeModeGroup->addButton(radio_edgeEnhance);
    radio_edgeStroke->setChecked(true); // 默认描边（Canny）
    edgeDetailLayout->addWidget(radio_edgeStroke);
    edgeDetailLayout->addWidget(radio_edgeEnhance);

    s_edgeThresh = createSlider("强边缘阈值/边缘下限阈值", 0, 255, 50, edgeDetailLayout);
    s_edgeThreshMax = createSlider("弱边缘阈值/边缘上限阈值", 0, 255, 200, edgeDetailLayout); // 新增上限，默认值设高一些

    // 使用金属（勾选时用金属色勾线，自动反色不可用）
    check_useMetalEdge = new QCheckBox("使用金属");
    check_useMetalEdge->setChecked(false);
    edgeDetailLayout->addWidget(check_useMetalEdge);
    s_edgeWidth = createSlider(QStringLiteral("金属勾线线宽 (像素)"), 1, 20, 1, edgeDetailLayout);
    s_edgeWidth->setToolTip(QStringLiteral("仅描边 + 使用金属时生效；圆角/倒角在 Option 菜单的描边高级设置里调。"));

    // 裸露金属勾线（当使用金属时，将在阻焊层开窗以露出铜）
    check_exposeMetalEdge = new QCheckBox("裸露金属勾线");
    check_exposeMetalEdge->setChecked(true);
    edgeDetailLayout->addWidget(check_exposeMetalEdge);

    s_autoInvert = createSlider("自动反色范围", -1, 50, 10, edgeDetailLayout);
    // 曲线边缘：收起时暂停，保留已选半径
    QGroupBox *group_edgeSmooth = new QGroupBox;
    m_groupEdgeSmooth = group_edgeSmooth;
    group_edgeSmooth->setObjectName("groupEdgeSmooth");
    QVBoxLayout *edgeSmoothGroupLayout = new QVBoxLayout(group_edgeSmooth);
    edgeSmoothGroupLayout->setContentsMargins(9, 4, 9, 9);
    check_edgeSmooth = new QCheckBox(group_edgeSmooth);
    check_edgeSmooth->setObjectName(QStringLiteral("edgeSmoothEnable"));
    check_edgeSmooth->hide(); // 功能开关已并入分组展开状态：展开=启用，收起=关闭
    QWidget *edgeSmoothDetailWidget = new QWidget(group_edgeSmooth);
    QVBoxLayout *edgeSmoothDetailLayout = new QVBoxLayout(edgeSmoothDetailWidget);
    edgeSmoothDetailLayout->setContentsMargins(0, 0, 0, 0);
    s_edgeSmooth = createSlider(QStringLiteral("曲线边缘 (平滑半径 像素)"), 0, 12, 8, edgeSmoothDetailLayout);
    edgeSmoothGroupLayout->addWidget(edgeSmoothDetailWidget);
    edgeDetailLayout->addWidget(group_edgeSmooth);
    m_collapsibleGroups.insert(group_edgeSmooth, edgeSmoothDetailWidget);
    m_groupToggleCheckbox.insert(group_edgeSmooth, check_edgeSmooth);
    group_edgeSmooth->installEventFilter(this);
    edgeSmoothDetailWidget->setMaximumHeight(0);
    edgeSmoothDetailWidget->hide();
    connect(check_edgeSmooth, &QCheckBox::toggled, this, [this, edgeSmoothDetailWidget](bool enabled) {
        toggleContent(edgeSmoothDetailWidget, enabled);
        if (!m_origin.isNull() && !m_isApplyingArgs && check_edgeEnable->isChecked()) updateProcess();
    });

    edgeOpLayout->addWidget(edgeDetailWidget);
    ctrl->addWidget(group_edgeOperation);

    // 初始状态：默认关闭，直接收起（不播动画）
    edgeDetailWidget->setProperty("automationExpanded", false);
    edgeDetailWidget->setMaximumHeight(0);
    edgeDetailWidget->hide();
    m_collapsibleGroups.insert(group_edgeOperation, edgeDetailWidget);
    m_groupToggleCheckbox.insert(group_edgeOperation, check_edgeEnable);
    group_edgeOperation->installEventFilter(this);

    auto updateEdgeControlState = [=]() {
        const bool enabled = check_edgeEnable->isChecked();
        if (edgeDetailWidget->property("automationExpanded").toBool() != enabled)
            toggleContent(edgeDetailWidget, enabled);
        // 当使用金属勾线时，自动反色范围不可用；裸露金属勾线仅在使用金属时显示
        if (check_useMetalEdge) {
            const bool useMetal = check_useMetalEdge->isChecked();
            s_autoInvert->setEnabled(!useMetal);
            if (check_exposeMetalEdge) check_exposeMetalEdge->setVisible(useMetal);
            const bool stroke = radio_edgeStroke && radio_edgeStroke->isChecked();
            const bool widthVisible = useMetal && stroke;
            if (s_edgeWidth) { s_edgeWidth->setEnabled(widthVisible); s_edgeWidth->setVisible(widthVisible); }
            if (s_edgeWidth) if (QLabel* wl = s_edgeWidth->property("valueLabel").value<QLabel*>()) wl->setVisible(widthVisible);
        }
    };

    connect(check_edgeEnable, &QCheckBox::toggled, [=](bool){
        updateEdgeControlState();
        updateProcess();
    });
    connect(radio_edgeStroke, &QRadioButton::toggled, [=](bool checked){
        updateEdgeControlState();
        if (checked) updateProcess();
    });
    connect(radio_edgeEnhance, &QRadioButton::toggled, [=](bool checked){
        updateEdgeControlState();
        if (checked) updateProcess();
    });
    connect(check_useMetalEdge, &QCheckBox::toggled, [=](bool){
        updateEdgeControlState();
        updateProcess();
    });
    connect(check_exposeMetalEdge, &QCheckBox::toggled, [=](bool){
        updateProcess();
    });
    updateEdgeControlState();

    setupRegionUI(ctrl);

    QGroupBox *group_actions = new QGroupBox;
    m_groupActions = group_actions;
    // 内容包进容器，便于整块收起/展开动画
    QWidget *actionsContent = new QWidget(group_actions);
    QVBoxLayout *actionsContentLayout = new QVBoxLayout(actionsContent);
    actionsContentLayout->setContentsMargins(0, 0, 0, 0);
    QVBoxLayout *actionLayout = new QVBoxLayout(group_actions);
    actionLayout->setContentsMargins(9, 4, 9, 9);
    QHBoxLayout *actionButtonsLayout = new QHBoxLayout;

    m_btnImport = new QPushButton;
    m_btnImport->setMinimumHeight(36); // 与导出按钮等高
    connect(m_btnImport, &QPushButton::clicked, this, &MainWindow::loadAndProcess);

    btn_export = new QPushButton;
    btn_export->setEnabled(false);
    btn_export->setMinimumHeight(36);
    // Fluent 强调色按钮（accent 属性由 FluentUI3Style 绘制，QSS 会覆盖样式）
    btn_export->setProperty("accent", true);
    connect(btn_export, &QPushButton::clicked, this, &MainWindow::exportLayers);
    actionButtonsLayout->addWidget(m_btnImport);
    actionButtonsLayout->addWidget(btn_export);
    actionsContentLayout->addLayout(actionButtonsLayout);
    actionLayout->addWidget(actionsContent);
    ctrl->addWidget(group_actions);
    m_collapsibleGroups.insert(group_actions, actionsContent);
    group_actions->installEventFilter(this);
    ctrl->addStretch();

    // Checkbox: 展开右侧预览（默认不勾选）
    check_expandPreviews = new QCheckBox;
    check_expandPreviews->setChecked(false);
    ctrl->addWidget(check_expandPreviews);

    // --- 右侧：四个生产层预览 ---
    QGridLayout *rightGrid = new QGridLayout;
    auto createSubLabel = [&](int idx, QLabel*& lbl) {
        QVBoxLayout *v = new QVBoxLayout;
        m_layerTitleLabels[idx] = new QLabel;
        v->addWidget(m_layerTitleLabels[idx]);
        lbl = new QLabel();
        lbl->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        lbl->setMinimumSize(200, 200);
        lbl->setAlignment(Qt::AlignCenter);
        lbl->setStyleSheet("QLabel { border: 1px dashed #3a3a3a; background-color: #1e1e1e; border-radius: 8px; }");
        v->addWidget(lbl);
        return v;
    };
    rightGrid->addLayout(createSubLabel(0, l_copper), 0, 0);
    rightGrid->addLayout(createSubLabel(1, l_mask), 0, 1);
    rightGrid->addLayout(createSubLabel(2, l_silk), 1, 0);
    rightGrid->addLayout(createSubLabel(3, l_bottom), 1, 1);

    m_layerPreviewKeys[l_copper] = "Top_Copper";
    m_layerPreviewKeys[l_mask] = "Top_Mask";
    m_layerPreviewKeys[l_silk] = "Top_Silk";
    m_layerPreviewKeys[l_bottom] = "Bottom_Mask";
    l_copper->installEventFilter(this);
    l_mask->installEventFilter(this);
    l_silk->installEventFilter(this);
    l_bottom->installEventFilter(this);

    // 使用一个包装 widget 包含右侧预览，以便通过 show/hide 控制展示
    QWidget *rightPanel = new QWidget;
    rightPanel->setLayout(rightGrid);

    // 初始不展示（复选框默认不勾选）；展开/收起带宽度动画
    rightPanel->setMaximumWidth(0);
    rightPanel->setMinimumWidth(0);
    rightPanel->hide();

    // 中间控制台放入可滚动区域：全部分组展开时一屏放不下，
    // 支持鼠标滚轮 / 触控板 / 触摸屏上下滚动（类似编辑器）。
    QWidget *ctrlContainer = new QWidget;
    ctrlContainer->setLayout(ctrl);
    QScrollArea *ctrlScroll = new QScrollArea;
    ctrlScroll->setWidgetResizable(true);
    ctrlScroll->setWidget(ctrlContainer);
    ctrlScroll->setFrameShape(QFrame::NoFrame);
    ctrlScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_controlScroll = ctrlScroll;
    ctrlScroll->installEventFilter(this); ctrlContainer->installEventFilter(this);
    updateControlWidth();
    QScroller::grabGesture(ctrlScroll->viewport(), QScroller::TouchGesture); // 触摸屏/触控板拖拽滚动

    // 预览区与参数区之间放可拖动分隔条：鼠标拖动边界即可调整两区宽度（位置持久化）。
    QWidget *leftPanel = new QWidget;
    leftPanel->setLayout(leftLayout);
    m_mainSplitter = new QSplitter(Qt::Horizontal, central);
    m_mainSplitter->setChildrenCollapsible(false);
    m_mainSplitter->setHandleWidth(6);
    m_mainSplitter->addWidget(leftPanel);
    m_mainSplitter->addWidget(ctrlScroll);
    m_mainSplitter->setStretchFactor(0, 4);
    m_mainSplitter->setStretchFactor(1, 1);
    m_mainSplitter->setSizes({820, 360});
    {
        QSettings splitSettings;
        const QByteArray splitState = splitSettings.value(QStringLiteral("ui/mainSplitter")).toByteArray();
        if (!splitState.isEmpty()) m_mainSplitter->restoreState(splitState);
    }
    mainLayout->addWidget(m_mainSplitter, 1);
    mainLayout->addWidget(rightPanel, 0);

    // 切换展开时直接显示/隐藏右侧面板（带横向展开动画）
    connect(check_expandPreviews, &QCheckBox::toggled, [=](bool checked){
        toggleContent(rightPanel, checked, true);
    });

    setCentralWidget(central);
    resize(1200, 800); // 初始窗口大小

    // 顶部菜单：File / Option / 性能
    m_fileMenu = menuBar()->addMenu(QStringLiteral("File"));
    m_importImageAction = m_fileMenu->addAction(QString());
    connect(m_importImageAction, &QAction::triggered, this, &MainWindow::loadAndProcess);
    action_exportLayers = m_fileMenu->addAction(QString());
    action_exportLayers->setEnabled(false);
    connect(action_exportLayers, &QAction::triggered, this, &MainWindow::exportLayers);
    m_saveProjectAction = m_fileMenu->addAction(QString());
    connect(m_saveProjectAction, &QAction::triggered, this, &MainWindow::saveProject);
    m_importProjectAction = m_fileMenu->addAction(QString());
    connect(m_importProjectAction, &QAction::triggered, this, &MainWindow::importProject);
    m_paintLiveAction = m_fileMenu->addAction(QString());
    connect(m_paintLiveAction, &QAction::triggered, this, &MainWindow::openPaintEditor);

    m_optionMenu = menuBar()->addMenu(QStringLiteral("Option"));
    m_edgeMenu = m_optionMenu->addMenu(QString());
    m_strokeAdvancedAction = m_edgeMenu->addAction(QString());
    connect(m_strokeAdvancedAction, &QAction::triggered, this, &MainWindow::openStrokeAdvancedDialog);
    m_experimentalMenu = m_edgeMenu->addMenu(QString());
    m_filterPreprocessAction = m_experimentalMenu->addAction(QString());
    connect(m_filterPreprocessAction, &QAction::triggered, this, &MainWindow::openFilterPreprocessDialog);
    m_dpAction = m_experimentalMenu->addAction(QString());
    connect(m_dpAction, &QAction::triggered, this, &MainWindow::openDouglasPeuckerDialog);

    // 顶部「性能」菜单：渲染后端（自动 / 仅 CPU / GPU）+ 设备与线程信息。
    m_perfMenu = menuBar()->addMenu(QString());
    m_backendMenu = m_perfMenu->addMenu(QString());
    auto *backendGroup = new QActionGroup(this);
    backendGroup->setExclusive(true);
    QVector<QAction *> backendActions;
    const QStringList backendIds{QStringLiteral("renderBackendAuto"),
                                 QStringLiteral("renderBackendCpu"),
                                 QStringLiteral("renderBackendGpu")};
    for (int index = 0; index < backendIds.size(); ++index) {
        QAction *action = m_backendMenu->addAction(QString());
        action->setObjectName(backendIds[index]);
        action->setCheckable(true);
        action->setChecked(m_renderBackendIndex == index);
        action->setData(index);
        backendGroup->addAction(action);
        backendActions.append(action);
        connect(action, &QAction::triggered, this, [this, index]() { applyRenderBackend(index); });
    }
    m_renderBackendActions = backendActions;
    m_gpuInfoAction = m_perfMenu->addAction(QString());
    m_gpuInfoAction->setEnabled(false);
    m_threadInfoAction = m_perfMenu->addAction(QString());
    m_threadInfoAction->setEnabled(false);

    // MCP 服务设置：端口、开关与连接状态集中在这里，状态栏不再常驻地址。
    action_mcpSettings = m_optionMenu->addAction(QString());
    connect(action_mcpSettings, &QAction::triggered, this, &MainWindow::showMcpSettings);

    // 界面缩放：按比例缩放全局字体（立即生效、无需重启），
    // 防止小屏幕/高分屏下界面显示不全；选择会持久化，下次启动自动应用。
    m_scaleMenu = m_optionMenu->addMenu(QString());
    auto *scaleGroup = new QActionGroup(this);
    scaleGroup->setExclusive(true);
    const double currentScale = QSettings().value(QStringLiteral("ui/scale"), 1.0).toDouble();
    const double scales[] = {0.75, 0.8, 0.9, 1.0, 1.1, 1.25, 1.5};
    for (double s : scales) {
        QAction *act = m_scaleMenu->addAction(QStringLiteral("%1%").arg(qRound(s * 100)));
        act->setCheckable(true);
        act->setChecked(qFuzzyCompare(s, currentScale));
        scaleGroup->addAction(act);
        connect(act, &QAction::triggered, this, [s]() {
            QSettings().setValue(QStringLiteral("ui/scale"), s);
            QFont f;
            f.setFamily(QStringLiteral("Microsoft YaHei"));
            f.setPixelSize(qMax(8, qRound(13.0 * s)));
            f.setHintingPreference(QFont::PreferNoHinting);
            qApp->setFont(f);
        });
    }

    // 语言切换：中文（简体） / English（立即生效、本地持久化）
    m_languageMenu = m_optionMenu->addMenu(QString());
    auto *langGroup = new QActionGroup(this);
    langGroup->setExclusive(true);
    m_langZhAction = m_languageMenu->addAction(QStringLiteral("中文（简体）"));
    m_langZhAction->setObjectName(QStringLiteral("langZhCN"));
    m_langZhAction->setCheckable(true);
    m_langZhAction->setChecked(!AppLang::isEnglish());
    langGroup->addAction(m_langZhAction);
    connect(m_langZhAction, &QAction::triggered, this, [this]() { applyLanguage(AppLang::Language::ZhCN); });

    m_langEnAction = m_languageMenu->addAction(QStringLiteral("English"));
    m_langEnAction->setObjectName(QStringLiteral("langEn"));
    m_langEnAction->setCheckable(true);
    m_langEnAction->setChecked(AppLang::isEnglish());
    langGroup->addAction(m_langEnAction);
    connect(m_langEnAction, &QAction::triggered, this, [this]() { applyLanguage(AppLang::Language::En); });

    // 显示抗锯齿：默认关闭，关闭时预览按最近邻绘制，画面最多 5 种颜色（不计灯光），
    // 避免插值出中间色干扰对实际出稿配色的判断；开关本地持久化。
    action_antialias = m_optionMenu->addAction(QString());
    action_antialias->setCheckable(true);
    m_previewSmooth = QSettings().value(QStringLiteral("ui/antialias"), false).toBool();
    action_antialias->setChecked(m_previewSmooth);
    connect(action_antialias, &QAction::toggled, this, [this](bool enabled) {
        m_previewSmooth = enabled;
        QSettings().setValue(QStringLiteral("ui/antialias"), enabled);
        if (!m_previewComposite.isNull()) updateCompositePreview(m_previewComposite);
        for (auto it = m_layerPreviewStates.begin(); it != m_layerPreviewStates.end(); ++it)
            if (!it.key()->isHidden()) updateLayerPreview(it.key(), m_previewLayers.value(m_layerPreviewKeys.value(it.key())), it.value());
        if (!m_origin.isNull() && !m_isApplyingArgs) updateProcess();
    });

    // 颜色设置：自定义沉金/OSP/喷锡/裸露基材显示色值（本地持久化，与 .pcblg 工程无关）
    m_colorAction = m_optionMenu->addAction(QString());
    connect(m_colorAction, &QAction::triggered, this, &MainWindow::openColorSettingsDialog);

    // 重置所有本地设置（界面缩放 / 语言 / 自定义色值）
    m_resetAction = m_optionMenu->addAction(QString());
    connect(m_resetAction, &QAction::triggered, this, &MainWindow::resetAllSettings);

    retranslateUi();
}

void MainWindow::toggleContent(QWidget *content, bool expand, bool horizontal) {
    if (!content) return;
    content->setProperty("automationExpanded", expand);

    // 取消进行中的动画，避免新旧动画竞争（如快速连点）
    if (QPropertyAnimation *old = m_collapseAnims.value(content, nullptr)) {
        old->stop();
        m_collapseAnims.remove(content);
        old->deleteLater();
    }

    const QByteArray propName = horizontal ? "maximumWidth" : "maximumHeight";
    const int targetSize = horizontal ? content->sizeHint().width() : content->sizeHint().height();

    if (expand) {
        // 已展开（或正在展开）则无需处理
        if (content->isVisible() && content->maximumWidth() != 0 && content->maximumHeight() != 0) return;
        if (horizontal) { content->setMaximumWidth(0); content->setMinimumWidth(0); }
        else { content->setMaximumHeight(0); }
        content->show();
        QPropertyAnimation *anim = new QPropertyAnimation(content, propName, this);
        anim->setDuration(180);
        anim->setEasingCurve(QEasingCurve::InOutCubic);
        anim->setStartValue(0);
        anim->setEndValue(targetSize);
        connect(anim, &QPropertyAnimation::finished, this, [this, content, anim, horizontal, targetSize]() {
            // 横向面板保持展开宽度（有 stretch 参与布局，复位会跳变）；纵向复位上限避免内容变化被裁剪
            if (horizontal) content->setMaximumWidth(targetSize);
            else content->setMaximumHeight(QWIDGETSIZE_MAX);
            m_collapseAnims.remove(content);
            anim->deleteLater();
        });
        m_collapseAnims.insert(content, anim);
        anim->start();
    } else {
        if (content->isHidden()) return; // 已收起
        const int startSize = horizontal ? content->width() : content->height();
        if (startSize <= 0) return;
        QPropertyAnimation *anim = new QPropertyAnimation(content, propName, this);
        anim->setDuration(180);
        anim->setEasingCurve(QEasingCurve::InOutCubic);
        anim->setStartValue(startSize);
        anim->setEndValue(0);
        connect(anim, &QPropertyAnimation::finished, this, [this, content, anim, horizontal]() {
            if (horizontal) content->setMaximumWidth(0);
            else content->setMaximumHeight(0);
            content->hide();
            m_collapseAnims.remove(content);
            anim->deleteLater();
        });
        m_collapseAnims.insert(content, anim);
        anim->start();
    }
}

void MainWindow::openColorSettingsDialog() {
    struct ColorRow { QString name; QString key; QColor value; QPushButton *btn; };
    // 与 imageprocessor.cpp 中的默认值保持一致
    const QVector<QColor> defaults = {
        QColor(240, 217, 140),   // 沉金
        QColor(240, 170, 147),   // OSP #F0AA93
        QColor(200, 200, 215),   // 喷锡
        QColor(153, 187, 119),   // 裸露基材
        QColor(0, 50, 150),      // 蓝色阻焊
        QColor(10, 10, 10),      // 黑色阻焊
        QColor(150, 0, 0),       // 红色阻焊
        QColor(0, 100, 50),      // 绿色阻焊
        QColor(240, 240, 240),   // 白色阻焊
        QColor(192, 167, 13),    // 黄色阻焊 #C0A70D
        QColor(26, 0, 31)        // 紫色阻焊 #1A001F
    };

    QVector<ColorRow> rows;
    rows.append(ColorRow{AppLang::tr("沉金", "ENIG"),            QStringLiteral("colors/enig"),       ImageProcessor::getCustomEnigColor(),          nullptr});
    rows.append(ColorRow{AppLang::tr("OSP", "OSP"),             QStringLiteral("colors/osp"),        ImageProcessor::getCustomOspColor(),           nullptr});
    rows.append(ColorRow{AppLang::tr("喷锡", "HASL"),            QStringLiteral("colors/hasl"),       ImageProcessor::getCustomHaslColor(),          nullptr});
    rows.append(ColorRow{AppLang::tr("裸露基材", "Bare Substrate"), QStringLiteral("colors/bare"),     ImageProcessor::getCustomBareSubstrateColor(), nullptr});
    rows.append(ColorRow{AppLang::tr("蓝色阻焊", "Blue Mask"),   QStringLiteral("colors/maskBlue"),   ImageProcessor::getCustomMaskBlueColor(),      nullptr});
    rows.append(ColorRow{AppLang::tr("黑色阻焊", "Black Mask"),  QStringLiteral("colors/maskBlack"),  ImageProcessor::getCustomMaskBlackColor(),     nullptr});
    rows.append(ColorRow{AppLang::tr("红色阻焊", "Red Mask"),    QStringLiteral("colors/maskRed"),    ImageProcessor::getCustomMaskRedColor(),       nullptr});
    rows.append(ColorRow{AppLang::tr("绿色阻焊", "Green Mask"),  QStringLiteral("colors/maskGreen"),  ImageProcessor::getCustomMaskGreenColor(),     nullptr});
    rows.append(ColorRow{AppLang::tr("白色阻焊", "White Mask"),  QStringLiteral("colors/maskWhite"),  ImageProcessor::getCustomMaskWhiteColor(),     nullptr});
    rows.append(ColorRow{AppLang::tr("黄色阻焊", "Yellow Mask"), QStringLiteral("colors/maskYellow"), ImageProcessor::getCustomMaskYellowColor(),    nullptr});
    rows.append(ColorRow{AppLang::tr("紫色阻焊", "Purple Mask"), QStringLiteral("colors/maskPurple"), ImageProcessor::getCustomMaskPurpleColor(),    nullptr});

    // 打开对话框时的初始值：供「还原」按钮恢复（与出厂默认值不同）
    QVector<QColor> initialValues;
    for (const ColorRow& r : rows) initialValues.append(r.value);

    QDialog dlg(this);
    dlg.setWindowTitle(AppLang::tr("颜色设置", "Color Settings"));
    dlg.setModal(true);
    dlg.setMinimumWidth(520);

    QVBoxLayout *lay = new QVBoxLayout(&dlg);
    lay->setSpacing(10);
    lay->addWidget(new QLabel(AppLang::tr(
        "自定义各工艺与阻焊层的显示色值（本地持久化，与 .pcblg 工程无关）：\n"
        "修改 OSP 色值后，OSP 金属匹配色相也会跟随新色值。",
        "Customize display colors for surface finishes and solder masks (persisted locally, independent of .pcblg):\n"
        "Changing OSP color also updates the OSP metal hue matching target."), &dlg));

    // 更新色块按钮（左侧小色块图标 + 右侧十六进制值）
    auto updateSwatch = [](ColorRow& row) {
        const QSize sz(24, 22); // 小色块，不覆盖文字
        QPixmap pm(sz);
        pm.fill(row.value);
        row.btn->setIcon(QIcon(pm));
        row.btn->setIconSize(sz);
        row.btn->setText(row.value.name().toUpper());
    };

    for (int i = 0; i < rows.size(); ++i) {
        QHBoxLayout *hl = new QHBoxLayout;
        QLabel *nameLbl = new QLabel(rows[i].name, &dlg);
        nameLbl->setMinimumWidth(110);
        hl->addWidget(nameLbl);

        rows[i].btn = new QPushButton(&dlg);
        rows[i].btn->setFixedSize(150, 30); // 小色块图标 + 十六进制文字并排
        rows[i].btn->setToolTip(AppLang::tr("点击选择颜色", "Click to pick color"));
        hl->addWidget(rows[i].btn);

        QPushButton *resetBtn = new QPushButton(AppLang::tr("重置", "Reset"), &dlg);
        resetBtn->setFixedWidth(72);
        hl->addWidget(resetBtn);
        hl->addStretch();
        lay->addLayout(hl);

        const int idx = i;
        connect(rows[i].btn, &QPushButton::clicked, &dlg, [&rows, idx, &dlg, &updateSwatch]() {
            QColor c = QColorDialog::getColor(rows[idx].value, &dlg,
                                              AppLang::tr("选择颜色 - %1", "Pick Color - %1").arg(rows[idx].name));
            if (c.isValid()) {
                rows[idx].value = c;
                updateSwatch(rows[idx]);
            }
        });
        connect(resetBtn, &QPushButton::clicked, &dlg, [&rows, idx, &defaults, &updateSwatch]() {
            rows[idx].value = defaults[idx];
            updateSwatch(rows[idx]);
        });
        updateSwatch(rows[i]);
    }

    QDialogButtonBox *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QPushButton *revertBtn = box->addButton(AppLang::tr("还原", "Revert"), QDialogButtonBox::ResetRole);
    QPushButton *resetAllBtn = box->addButton(AppLang::tr("全部恢复默认", "Restore Defaults"), QDialogButtonBox::ResetRole);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    // 还原：恢复为打开对话框前已保存的色值
    connect(revertBtn, &QPushButton::clicked, &dlg, [&rows, &initialValues, &updateSwatch]() {
        for (int i = 0; i < rows.size(); ++i) {
            rows[i].value = initialValues[i];
            updateSwatch(rows[i]);
        }
    });
    // 全部恢复默认：恢复为出厂默认色值
    connect(resetAllBtn, &QPushButton::clicked, &dlg, [&rows, &defaults, &updateSwatch]() {
        for (int i = 0; i < rows.size(); ++i) {
            rows[i].value = defaults[i];
            updateSwatch(rows[i]);
        }
    });
    lay->addWidget(box);

    if (dlg.exec() == QDialog::Accepted) {
        QSettings s;
        ImageProcessor::setCustomEnigColor(rows[0].value);
        ImageProcessor::setCustomOspColor(rows[1].value);
        ImageProcessor::setCustomHaslColor(rows[2].value);
        ImageProcessor::setCustomBareSubstrateColor(rows[3].value);
        ImageProcessor::setCustomMaskBlueColor(rows[4].value);
        ImageProcessor::setCustomMaskBlackColor(rows[5].value);
        ImageProcessor::setCustomMaskRedColor(rows[6].value);
        ImageProcessor::setCustomMaskGreenColor(rows[7].value);
        ImageProcessor::setCustomMaskWhiteColor(rows[8].value);
        ImageProcessor::setCustomMaskYellowColor(rows[9].value);
        ImageProcessor::setCustomMaskPurpleColor(rows[10].value);
        s.setValue(QStringLiteral("colors/enig"), rows[0].value);
        s.setValue(QStringLiteral("colors/osp"),  rows[1].value);
        s.setValue(QStringLiteral("colors/hasl"), rows[2].value);
        s.setValue(QStringLiteral("colors/bare"), rows[3].value);
        s.setValue(QStringLiteral("colors/maskBlue"),  rows[4].value);
        s.setValue(QStringLiteral("colors/maskBlack"), rows[5].value);
        s.setValue(QStringLiteral("colors/maskRed"),   rows[6].value);
        s.setValue(QStringLiteral("colors/maskGreen"), rows[7].value);
        s.setValue(QStringLiteral("colors/maskWhite"), rows[8].value);
        s.setValue(QStringLiteral("colors/maskYellow"), rows[9].value);
        s.setValue(QStringLiteral("colors/maskPurple"), rows[10].value);
        if (!m_origin.isNull()) updateProcess(); // 有图时立即重新渲染应用新色值
    }
}

void MainWindow::resetAllSettings() {
    const QMessageBox::StandardButton ret = QMessageBox::question(
        this,
        AppLang::tr("重置所有设置", "Reset All Settings"),
        AppLang::tr("将清除所有本地设置（界面缩放、语言、自定义色值）并恢复默认值。\n\n确定继续吗？",
                    "This will clear all local settings (UI scale, language, custom colors) and restore defaults.\n\nContinue?"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ret != QMessageBox::Yes) return;

    // 清空 QSettings 全部键（界面缩放 / 语言 / 自定义色值）
    QSettings s;
    s.remove(QString());

    // 恢复默认色值
    ImageProcessor::setCustomEnigColor(QColor(240, 217, 140));
    ImageProcessor::setCustomOspColor(QColor(240, 170, 147));
    ImageProcessor::setCustomHaslColor(QColor(200, 200, 215));
    ImageProcessor::setCustomBareSubstrateColor(QColor(153, 187, 119));
    ImageProcessor::setCustomMaskBlueColor(QColor(0, 50, 150));
    ImageProcessor::setCustomMaskBlackColor(QColor(10, 10, 10));
    ImageProcessor::setCustomMaskRedColor(QColor(150, 0, 0));
    ImageProcessor::setCustomMaskGreenColor(QColor(0, 100, 50));
    ImageProcessor::setCustomMaskWhiteColor(QColor(240, 240, 240));
    ImageProcessor::setCustomMaskYellowColor(QColor(192, 167, 13));
    ImageProcessor::setCustomMaskPurpleColor(QColor(26, 0, 31));

    // 恢复默认字体（13px 微软雅黑），并同步缩放菜单勾选态
    QFont f;
    f.setFamily(QStringLiteral("Microsoft YaHei"));
    f.setPixelSize(13);
    f.setHintingPreference(QFont::PreferNoHinting);
    qApp->setFont(f);
    if (m_scaleMenu) {
        for (QAction *act : m_scaleMenu->actions()) {
            act->setChecked(act->text() == QStringLiteral("100%"));
        }
    }
    applyLanguage(AppLang::Language::ZhCN, false);

    // 有图时立即按默认色值重新渲染
    if (!m_origin.isNull()) updateProcess();

    QMessageBox::information(this, AppLang::tr("重置完成", "Reset Complete"),
        AppLang::tr("所有本地设置已恢复默认。", "All local settings have been restored to defaults."));
}

QString MainWindow::currentSurfaceFinishKey() const {
    if (!combo_surfaceFinish) return QStringLiteral("沉金 (金黄色)");
    const QString data = combo_surfaceFinish->currentData().toString();
    return data.isEmpty() ? combo_surfaceFinish->currentText() : data;
}

QString MainWindow::currentMaskColorKey() const {
    if (!combo_maskColor) return QStringLiteral("蓝色");
    const QString data = combo_maskColor->currentData().toString();
    return data.isEmpty() ? combo_maskColor->currentText() : data;
}

QString MainWindow::sliderTitle(const QSlider* slider) const {
    if (!slider) return QString();
    const QVariant paramIdx = slider->property("regionParamIndex");
    if (paramIdx.isValid()) return Regions::title(paramIdx.toInt());
    const QString zh = slider->property("titleZh").toString();
    const QString en = slider->property("titleEn").toString();
    if (AppLang::isEnglish() && !en.isEmpty()) return en;
    if (!zh.isEmpty()) return zh;
    return slider->property("valueTitle").toString();
}

void MainWindow::updateSliderLabelText(QSlider* slider) {
    if (!slider) return;
    QLabel* lbl = slider->property("valueLabel").value<QLabel*>();
    if (!lbl) return;
    const QString title = sliderTitle(slider);
    QString text = QStringLiteral("%1: %2").arg(title).arg(slider->value());
    if (slider == s_gold) {
        if (slider->value() < 0)
            text += AppLang::tr("（全部开窗铺铜）", " (Full Copper Open)");
        else if (slider->value() >= Regions::NoMetalThreshold)
            text += AppLang::tr("（无金属）", " (No Metal)");
    } else if (slider == s_silk) {
        if (slider->value() < 0)
            text += AppLang::tr("（全部触发）", " (All On)");
        else if (slider->value() >= Regions::SilkDisableThreshold)
            text += AppLang::tr("（全部不触发）", " (All Off)");
    } else if (slider == s_copperDepth) {
        if (slider->value() < 0)
            text += AppLang::tr("（全部触发）", " (All On)");
        else if (slider->value() >= Regions::CopperDisableThreshold)
            text += AppLang::tr("（全部不触发）", " (All Off)");
    }
    lbl->setText(text);
}

void MainWindow::bindSliderLabelEdit(QLabel* label, QSlider* slider) {
    if (!label || !slider) return;
    label->setCursor(Qt::PointingHandCursor);
    label->setProperty("targetSlider", QVariant::fromValue(static_cast<QObject*>(slider)));
    label->setToolTip(AppLang::tr("点击可手动输入精确数值", "Click to enter an exact value"));
    label->installEventFilter(this);
}

void MainWindow::openInlineSliderEditor(QLabel* label, QSlider* slider) {
    if (!label || !slider || !slider->isEnabled() || !label->parentWidget()) return;
    if (QWidget* existing = label->property("inlineEditor").value<QWidget*>()) {
        if (QSpinBox* spin = existing->findChild<QSpinBox*>()) {
            spin->setFocus();
            spin->selectAll();
        }
        return;
    }
    QBoxLayout* ownerLayout = findOwnerBoxLayout(label->parentWidget()->layout(), label);
    if (!ownerLayout) return;
    const int index = ownerLayout->indexOf(label);
    if (index < 0) return;

    QWidget* editorRow = new QWidget(label->parentWidget());
    auto* rowLay = new QHBoxLayout(editorRow);
    rowLay->setContentsMargins(0, 0, 0, 0);
    rowLay->setSpacing(6);

    QString title = sliderTitle(slider);
    if (title.isEmpty()) title = label->text().section(':', 0, 0).trimmed();
    QLabel* titleLbl = new QLabel(title + QStringLiteral(":"), editorRow);
    titleLbl->setWordWrap(true);

    QSpinBox* spin = new QSpinBox(editorRow);
    spin->setRange(slider->minimum(), slider->maximum());
    spin->setSingleStep(qMax(1, slider->singleStep()));
    spin->setValue(slider->value());
    spin->setAccelerated(true);
    spin->setKeyboardTracking(false);
    spin->setMinimumWidth(72);

    rowLay->addWidget(titleLbl, 1);
    rowLay->addWidget(spin, 0);

    label->setProperty("inlineEditor", QVariant::fromValue(editorRow));
    label->hide();
    ownerLayout->insertWidget(index, editorRow);

    struct InlineSpinGuard : QObject {
        QPointer<QLabel> label;
        QPointer<QSlider> slider;
        QPointer<QWidget> editorRow;
        QPointer<QSpinBox> spin;
        bool finished = false;
        bool cancelled = false;

        InlineSpinGuard(QLabel* l, QSlider* s, QWidget* row, QSpinBox* sp)
            : QObject(row), label(l), slider(s), editorRow(row), spin(sp) {}

        void finish(bool commit) {
            if (finished) return;
            finished = true;
            int newVal = slider ? slider->value() : 0;
            bool shouldApply = false;
            if (commit && !cancelled && spin && slider) {
                spin->interpretText();
                newVal = qBound(slider->minimum(), spin->value(), slider->maximum());
                shouldApply = (newVal != slider->value());
            }
            if (label) {
                label->setProperty("inlineEditor", QVariant());
                label->show();
            }
            if (editorRow) {
                editorRow->hide();
                editorRow->deleteLater();
            }
            if (shouldApply && slider) {
                slider->setValue(newVal);
            }
        }

        bool eventFilter(QObject* watched, QEvent* event) override {
            if (watched == spin) {
                if (event->type() == QEvent::KeyPress) {
                    auto* ke = static_cast<QKeyEvent*>(event);
                    if (ke->key() == Qt::Key_Escape) {
                        cancelled = true;
                        finish(false);
                        return true;
                    }
                    if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
                        finish(true);
                        return true;
                    }
                } else if (event->type() == QEvent::FocusOut) {
                    QTimer::singleShot(0, this, [this]() { finish(!cancelled); });
                }
            }
            return QObject::eventFilter(watched, event);
        }
    };

    auto* guard = new InlineSpinGuard(label, slider, editorRow, spin);
    spin->installEventFilter(guard);
    connect(spin, &QSpinBox::editingFinished, guard, [guard]() { guard->finish(!guard->cancelled); });
    spin->setFocus(Qt::MouseFocusReason);
    spin->selectAll();
}

void MainWindow::applyLanguage(AppLang::Language lang, bool persist) {
    AppLang::setLanguage(lang, persist);
    if (m_langZhAction) m_langZhAction->setChecked(lang == AppLang::Language::ZhCN);
    if (m_langEnAction) m_langEnAction->setChecked(lang == AppLang::Language::En);
    retranslateUi();
}

void MainWindow::retranslateUi() {
    auto setComboItems = [](QComboBox* combo, const QStringList& labels, const QStringList& dataKeys = {}) {
        if (!combo) return;
        const int idx = combo->currentIndex();
        QSignalBlocker blocker(combo);
        combo->clear();
        for (int i = 0; i < labels.size(); ++i) {
            if (i < dataKeys.size()) combo->addItem(labels[i], dataKeys[i]);
            else combo->addItem(labels[i]);
        }
        if (idx >= 0 && idx < combo->count()) combo->setCurrentIndex(idx);
    };

    if (m_fileMenu) m_fileMenu->setTitle(AppLang::tr("文件", "File"));
    if (m_importImageAction) m_importImageAction->setText(AppLang::tr("导入图片", "Import Image..."));
    if (action_exportLayers) action_exportLayers->setText(AppLang::tr("导出图纸", "Export Layers..."));
    if (m_saveProjectAction) m_saveProjectAction->setText(AppLang::tr("保存工程...", "Save Project..."));
    if (m_importProjectAction) m_importProjectAction->setText(AppLang::tr("导入工程...", "Open Project..."));
    if (m_paintLiveAction) m_paintLiveAction->setText(AppLang::tr("画图实时编辑", "Live Edit in Paint"));

    if (m_optionMenu) m_optionMenu->setTitle(AppLang::tr("选项", "Option"));
    if (m_edgeMenu) m_edgeMenu->setTitle(AppLang::tr("边缘处理", "Edge Processing"));
    if (m_strokeAdvancedAction) m_strokeAdvancedAction->setText(AppLang::tr("描边高级设置...", "Stroke Advanced..."));
    if (m_experimentalMenu) m_experimentalMenu->setTitle(AppLang::tr("实验性功能", "Experimental"));
    if (m_filterPreprocessAction) m_filterPreprocessAction->setText(AppLang::tr("滤波预处理", "Prefilter Settings..."));
    if (m_dpAction) m_dpAction->setText(AppLang::tr("道格拉斯-普克抽稀", "Douglas-Peucker..."));
    if (action_mcpSettings) action_mcpSettings->setText(AppLang::tr("MCP 服务设置...", "MCP Server Settings..."));
    if (m_scaleMenu) m_scaleMenu->setTitle(AppLang::tr("界面缩放", "UI Scale"));
    if (m_languageMenu) m_languageMenu->setTitle(AppLang::tr("语言 / Language", "Language / 语言"));
    if (action_antialias) {
        action_antialias->setText(AppLang::tr("抗锯齿显示", "Antialiased Preview"));
        action_antialias->setToolTip(AppLang::tr("关闭时预览按最近邻缩放，除灯光外最多 5 种颜色；打开后边界会被插值平滑。",
                                                 "When off, preview uses nearest-neighbor scaling with up to 5 colors (excluding LEDs); when on, edges are smoothed."));
    }
    if (m_colorAction) m_colorAction->setText(AppLang::tr("颜色设置...", "Color Settings..."));
    if (m_resetAction) m_resetAction->setText(AppLang::tr("重置所有设置...", "Reset All Settings..."));

    if (m_perfMenu) m_perfMenu->setTitle(AppLang::tr("性能", "Performance"));
    if (m_backendMenu) m_backendMenu->setTitle(AppLang::tr("渲染后端", "Render Backend"));
    const QStringList backendNames{
        AppLang::tr("自动（推荐）", "Auto (Recommended)"),
        AppLang::tr("仅 CPU（多线程）", "CPU Only (Multithreaded)"),
        AppLang::tr("GPU（OpenGL 计算）", "GPU (OpenGL Compute)")
    };
    for (int i = 0; i < m_renderBackendActions.size() && i < backendNames.size(); ++i) {
        if (m_renderBackendActions[i]) m_renderBackendActions[i]->setText(backendNames[i]);
    }
    const QString gpuName = ImageProcessor::gpuDeviceName();
    if (m_gpuInfoAction) {
        m_gpuInfoAction->setText(gpuName.isEmpty()
            ? AppLang::tr("GPU：未检测到（使用 CPU）", "GPU: Not Detected (CPU)")
            : AppLang::tr("GPU：%1", "GPU: %1").arg(gpuName));
    }
    if (m_threadInfoAction) {
        m_threadInfoAction->setText(AppLang::tr("CPU 线程数：%1", "CPU Threads: %1").arg(QThread::idealThreadCount()));
    }

    if (m_previewHintLabel) {
        m_previewHintLabel->setText(AppLang::tr(
            "<b>【预览区】滚轮缩放，中键/右键平移；区域编辑关闭时左键布灯</b>",
            "<b>[Preview] Wheel: zoom, Middle/Right drag: pan, Left click (regions off): place LED</b>"));
    }
    if (l_composite && m_origin.isNull()) {
        l_composite->setText(AppLang::tr("请导入图片...", "Please import an image..."));
    }
    if (m_ctrlTitleLabel) m_ctrlTitleLabel->setText(AppLang::tr("<b>核心参数控制</b>", "<b>Core Parameters</b>"));
    if (m_groupBasic) m_groupBasic->setTitle(AppLang::tr("基础参数：全局", "Basic Parameters: Global"));
    if (m_surfaceFinishLabel) m_surfaceFinishLabel->setText(AppLang::tr("表面处理工艺:", "Surface Finish:"));
    setComboItems(combo_surfaceFinish,
        {AppLang::tr("沉金 (金黄色)", "ENIG (Gold)"),
         AppLang::tr("喷锡 (银色)", "HASL (Silver)"),
         AppLang::tr("OSP (玫瑰金)", "OSP (Rose Gold)")},
        {QStringLiteral("沉金 (金黄色)"), QStringLiteral("喷锡 (银色)"), QStringLiteral("OSP (玫瑰金)")});
    if (m_maskColorLabel) m_maskColorLabel->setText(AppLang::tr("阻焊颜色:", "Solder Mask Color:"));
    setComboItems(combo_maskColor,
        {AppLang::tr("蓝色", "Blue"), AppLang::tr("黑色", "Black"), AppLang::tr("红色", "Red"),
         AppLang::tr("绿色", "Green"), AppLang::tr("白色", "White"), AppLang::tr("黄色", "Yellow"), AppLang::tr("紫色", "Purple")},
        {QStringLiteral("蓝色"), QStringLiteral("黑色"), QStringLiteral("红色"),
         QStringLiteral("绿色"), QStringLiteral("白色"), QStringLiteral("黄色"), QStringLiteral("紫色")});
    if (m_enigRatioLabel) {
        m_enigRatioLabel->setToolTip(AppLang::tr("顶层铜与阻焊开窗的交集占整张图像面积的比例，包含金属勾线。",
                                                 "Ratio of exposed top copper (copper & mask opening) to total image area, including metal outlines."));
        if (m_enigTotalPixels > 0) {
            const double ratio = 100.0 * double(m_enigPixels) / double(m_enigTotalPixels);
            m_enigRatioLabel->setText(AppLang::tr("沉金比例为：%1%", "ENIG Ratio: %1%").arg(ratio, 0, 'f', 2));
        } else {
            m_enigRatioLabel->setText(AppLang::tr("沉金比例为：--", "ENIG Ratio: --"));
        }
        m_enigRatioLabel->setVisible(currentSurfaceFinishKey().contains(QStringLiteral("沉金")));
    }

    if (m_groupSpeck) m_groupSpeck->setTitle(AppLang::tr("细碎小点", "Speck Removal"));
    if (check_speckEnable) check_speckEnable->setToolTip(AppLang::tr("面积小于阈值的孤立小块会从各层移除，并用周围包裹的颜色回填。",
                                                                      "Isolated specks smaller than threshold are removed from layers and filled from surroundings."));
    if (s_speckArea) s_speckArea->setToolTip(AppLang::tr("连通块像素数小于该值时视为细碎小点；区域参数里可单独覆盖。",
                                                         "Connected components smaller than this area (px) are treated as specks; can be overridden per region."));

    if (m_groupGlobalMesh) m_groupGlobalMesh->setTitle(AppLang::tr("全局网点（网孔灰度丝印）", "Global Halftone Mesh (Silkscreen)"));
    if (check_globalMesh) check_globalMesh->setToolTip(AppLang::tr("开启后整张图按网孔灰度渲染丝印，区域里单独开启的网点优先级更高。",
                                                                     "Renders silkscreen as halftone dots globally; per-region halftone overrides when enabled."));
    if (m_globalMeshShapeLabel) m_globalMeshShapeLabel->setText(AppLang::tr("孔洞形状：", "Hole Shape:"));
    setComboItems(combo_globalMeshShape, {AppLang::tr("圆形孔洞", "Circle Holes"), AppLang::tr("方形孔洞", "Square Holes"), AppLang::tr("不规则圆点", "Irregular Dots"), AppLang::tr("不规则方块", "Irregular Squares")});
    if (m_globalMeshArrangementLabel) m_globalMeshArrangementLabel->setText(AppLang::tr("排列方式：", "Arrangement:"));
    setComboItems(combo_globalMeshArrangement, {AppLang::tr("自适应灰度", "Adaptive Grayscale"), AppLang::tr("网格排列", "Grid"), AppLang::tr("交错排列", "Staggered"), AppLang::tr("散乱排列", "Scattered")});
    if (m_globalMeshPolarityLabel) m_globalMeshPolarityLabel->setText(AppLang::tr("网点极性：", "Polarity:"));
    setComboItems(combo_globalMeshPolarity, {AppLang::tr("越亮越实心", "Brighter = Solid"), AppLang::tr("反转：越亮越透", "Inverted: Brighter = Open")});
    if (combo_globalMeshPolarity) combo_globalMeshPolarity->setToolTip(AppLang::tr("反转极性：点与背景互换颜色，表示的仍是同一灰度。",
                                                                                  "Invert polarity: swaps dots and background while representing the same tone."));

    if (m_groupLight) m_groupLight->setTitle(AppLang::tr("灯光 / 显示 / 布灯", "Lighting / Display / LEDs"));
    if (check_showLEDOverlay) check_showLEDOverlay->setText(AppLang::tr("在预览中叠加显示灯光与范围", "Overlay LED Light & Range in Preview"));
    if (m_btnAutoLed) m_btnAutoLed->setText(AppLang::tr("自动重心布灯", "Auto Centroid LEDs"));

    if (m_groupBareSubstrate) m_groupBareSubstrate->setTitle(AppLang::tr("裸露基材绑定", "Bare Substrate Binding"));
    if (radio_bareSubstrateGray) radio_bareSubstrateGray->setText(AppLang::tr("1. 绑定层次（用灰度判断）", "1. Bind by Grayscale Range"));
    if (radio_bareSubstrateColor) radio_bareSubstrateColor->setText(AppLang::tr("2. 绑定颜色（与基材色相似）", "2. Bind by Color Similarity"));

    if (group_edgeOperation) group_edgeOperation->setTitle(AppLang::tr("边缘操作", "Edge Operations"));
    if (radio_edgeStroke) radio_edgeStroke->setText(AppLang::tr("描边", "Stroke (Canny)"));
    if (radio_edgeEnhance) radio_edgeEnhance->setText(AppLang::tr("边缘增强", "Edge Enhance"));
    if (check_useMetalEdge) check_useMetalEdge->setText(AppLang::tr("使用金属", "Use Metal Outline"));
    if (s_edgeWidth) s_edgeWidth->setToolTip(AppLang::tr("仅描边 + 使用金属时生效；圆角/倒角在选项菜单的描边高级设置里调。",
                                                         "Active only with Stroke + Use Metal; corner rounding is in Option -> Stroke Advanced."));
    if (check_exposeMetalEdge) check_exposeMetalEdge->setText(AppLang::tr("裸露金属勾线", "Expose Metal Outline"));
    if (m_groupEdgeSmooth) m_groupEdgeSmooth->setTitle(AppLang::tr("曲线边缘", "Curved Edges"));
    if (check_edgeSmooth) check_edgeSmooth->setToolTip(AppLang::tr("按距离场重画交界：0 关闭；越大越平滑，L 形直角会保留，只是在半径内轻微圆角。",
                                                                     "Smooths layer boundaries via distance field: 0=off; preserves macro right angles."));
    if (s_edgeSmooth) s_edgeSmooth->setToolTip(AppLang::tr("按距离场重画交界：0 关闭；越大越平滑，L 形直角会保留，只是在半径内轻微圆角。",
                                                           "Smooths layer boundaries via distance field: 0=off; preserves macro right angles."));

    if (m_groupActions) m_groupActions->setTitle(AppLang::tr("图纸操作", "File Actions"));
    if (m_btnImport) m_btnImport->setText(AppLang::tr("导入图纸", "Import Image"));
    if (btn_export) btn_export->setText(AppLang::tr("导出图纸", "Export Layers"));
    if (check_expandPreviews) check_expandPreviews->setText(AppLang::tr("展开生产层预览", "Show Layer Previews"));

    const QString layerTitles[4] = {
        AppLang::tr("Top Copper (线路)", "Top Copper"),
        AppLang::tr("Top Mask (阻焊)", "Top Mask"),
        AppLang::tr("Top Silk (丝印)", "Top Silk"),
        AppLang::tr("Bottom Mask (透光)", "Bottom Mask")
    };
    for (int i = 0; i < 4; ++i) {
        if (m_layerTitleLabels[i]) m_layerTitleLabels[i]->setText(layerTitles[i]);
    }

    auto setTitles = [](QSlider* s, const char* zh, const char* en) {
        if (!s) return;
        s->setProperty("titleZh", QString::fromUtf8(zh));
        s->setProperty("titleEn", QString::fromUtf8(en));
    };
    setTitles(s_gold, "金色/银色判定", "Gold / Silver Threshold");
    if (s_gold) s_gold->setToolTip(AppLang::tr("拖到 -1：整张图全部开窗铺铜；拖到 360：整张图无金属", "Drag to -1: full copper & mask open; drag to 360: no metal across whole image"));
    setTitles(s_silk, "丝印阈值", "Silkscreen Threshold");
    if (s_silk) s_silk->setToolTip(AppLang::tr("拖到 -1：全部触发（非金属区全部覆盖丝印）；拖到 256：全部不触发（无丝印）", "Drag to -1: all on (silkscreen everywhere except metal); drag to 256: all off (no silkscreen)"));
    setTitles(s_trans, "基材透光阈值", "Bottom Light Threshold");
    setTitles(s_copperDepth, "敷铜层较深阈值", "Copper Depth Threshold");
    if (s_copperDepth) s_copperDepth->setToolTip(AppLang::tr("拖到 -1：全部触发（非金属非丝印区全部阻焊下铺铜）；拖到 256：全部不触发（无阻焊下铺铜）", "Drag to -1: all on (copper under mask everywhere except metal/silk); drag to 256: all off"));
    setTitles(s_speckArea, "细碎小点面积 (像素)", "Speck Min Area (px)");
    setTitles(s_globalMeshPitch, "网孔间距 (像素)", "Dot Pitch (px)");
    setTitles(s_globalMeshAngle, "排列角度", "Grid Angle");
    setTitles(s_globalMeshJitter, "抖动灰度 (曝光 -100..+100)", "Exposure Bias (-100..+100)");
    setTitles(s_globalMeshGrayMin, "灰度下限 (%)", "Gray Min (%)");
    setTitles(s_globalMeshGrayMax, "灰度上限 (%)", "Gray Max (%)");
    setTitles(s_globalMeshVariation, "斑点起伏 (大小不均)", "Dot Variation");
    setTitles(s_autoSense, "自动布灯敏感度(0关)", "Auto LED Sensitivity (0=Off)");
    setTitles(s_ledRad, "灯光散射半径", "LED Scatter Radius");
    setTitles(s_ledIntensity, "灯光中心不透明度", "LED Center Opacity");
    setTitles(s_bareSubstrateGrayA, "灰度下限A (%)", "Gray Min A (%)");
    setTitles(s_bareSubstrateGrayB, "灰度上限B (%)", "Gray Max B (%)");
    setTitles(s_bareSubstrateColorSimilarity, "颜色相似度C (%)", "Color Similarity C (%)");
    setTitles(s_edgeThresh, "强边缘阈值/边缘下限阈值", "Strong Edge / Min Threshold");
    setTitles(s_edgeThreshMax, "弱边缘阈值/边缘上限阈值", "Weak Edge / Max Threshold");
    setTitles(s_edgeWidth, "金属勾线线宽 (像素)", "Metal Outline Width (px)");
    setTitles(s_autoInvert, "自动反色范围", "Auto Invert Range");
    setTitles(s_edgeSmooth, "曲线边缘 (平滑半径 像素)", "Curved Edge Smooth Radius (px)");

    for (QSlider* s : m_registeredSliders) {
        updateSliderLabelText(s);
        if (QLabel* lbl = s->property("valueLabel").value<QLabel*>())
            lbl->setToolTip(AppLang::tr("点击可手动输入精确数值", "Click to enter an exact value"));
    }

    // 区域面板动态文案
    if (m_regionGroup) m_regionGroup->setTitle(AppLang::tr("区域选择/编辑", "Region Selection / Edit"));
    setComboItems(m_regionToolCombo, {AppLang::tr("选择", "Select"), AppLang::tr("矩形", "Rectangle"), AppLang::tr("套索", "Lasso"), AppLang::tr("画笔", "Brush"), AppLang::tr("魔棒", "Magic Wand"), AppLang::tr("智能套索", "Smart Lasso")});
    if (m_regionBrushSize && m_brushSizeLabel) {
        m_brushSizeLabel->setText(QStringLiteral("%1: %2").arg(sliderTitle(m_regionBrushSize)).arg(m_regionBrushSize->value()));
        m_brushSizeLabel->setToolTip(AppLang::tr("点击可手动输入精确数值", "Click to enter an exact value"));
    }
    if (m_wandTolerance) {
        m_wandTolerance->setToolTip(AppLang::tr("魔棒/智能套索的颜色纳入阈值：越大纳入的像素越多。", "Color tolerance for Magic Wand / Smart Lasso: larger values include more pixels."));
        if (m_wandToleranceLabel) {
            m_wandToleranceLabel->setText(QStringLiteral("%1: %2").arg(sliderTitle(m_wandTolerance)).arg(m_wandTolerance->value()));
            m_wandToleranceLabel->setToolTip(AppLang::tr("点击可手动输入精确数值", "Click to enter an exact value"));
        }
        if (m_autoLabel) m_autoLabel->setText(AppLang::tr("自动分区（当前纳入阈值 %1；切到魔棒工具可调）", "Auto Segment (Tolerance %1; adjust via Magic Wand)").arg(m_wandTolerance->value()));
    }
    if (m_wandGlobal) m_wandGlobal->setText(AppLang::tr("全图同色", "Global Color Match"));
    if (m_autoMinArea && m_autoMinAreaLabel) {
        m_autoMinAreaLabel->setText(AppLang::tr("最小区域面积: 大于图片 %1%", "Min Region Area: > %1% of image").arg(m_autoMinArea->value()));
        m_autoMinAreaLabel->setToolTip(AppLang::tr("点击可手动输入精确数值", "Click to enter an exact value"));
    }
    if (m_autoHole && m_autoHoleLabel) {
        m_autoHoleLabel->setText(AppLang::tr("忽略孔洞: 小于外框面积 %1%", "Ignore Holes: < %1% of bbox").arg(m_autoHole->value()));
        m_autoHoleLabel->setToolTip(AppLang::tr("点击可手动输入精确数值", "Click to enter an exact value"));
    }
    if (m_autoSegment) m_autoSegment->setText(AppLang::tr("自动一键分区", "Auto Segment"));
    if (m_autoMeshToggle) m_autoMeshToggle->setToolTip(AppLang::tr("只切换自动创建区域的网孔灰度丝印开关。", "Toggles halftone silkscreen only for auto-created regions."));
    setComboItems(m_regionOperation, {AppLang::tr("新增区域", "New Region"), AppLang::tr("增选", "Add"), AppLang::tr("减选", "Subtract")});
    if (m_regionHighlight) m_regionHighlight->setText(AppLang::tr("显示选区高光", "Highlight Selection"));
    if (m_regionBusy) m_regionBusy->setText(AppLang::tr("正在计算选区…", "Computing selection..."));
    if (m_regionRename) m_regionRename->setText(AppLang::tr("重命名", "Rename"));
    if (m_regionDelete) m_regionDelete->setText(AppLang::tr("删除区域", "Delete"));
    if (m_regionReset) m_regionReset->setText(AppLang::tr("重置局部调整", "Reset Local"));
    if (m_regionCopy) m_regionCopy->setText(AppLang::tr("复制局部调整", "Copy Local"));
    if (m_regionUndo) m_regionUndo->setText(AppLang::tr("撤销", "Undo"));
    if (m_regionRedo) m_regionRedo->setText(AppLang::tr("重做", "Redo"));
    if (auto* localGroup = qobject_cast<QGroupBox*>(m_localRegionGroup)) {
        if (!m_regions.current()) localGroup->setTitle(AppLang::tr("区域参数", "Region Parameters"));
    }
    if (m_localEdgeOverride) {
        m_localEdgeOverride->setText(AppLang::tr("覆盖全局边缘设置", "Override Global Edge Settings"));
        m_localEdgeOverride->setToolTip(AppLang::tr("关闭时沿用全局边缘参数；上方的区域关闭选项仍然生效。", "When off, inherits global edge settings; the disable toggle above still applies."));
    }
    if (m_localEdgeExcludeStroke) {
        m_localEdgeExcludeStroke->setText(AppLang::tr("仅关闭本区域的描边 / 增强", "Disable Stroke / Enhance in Region"));
        m_localEdgeExcludeStroke->setToolTip(AppLang::tr("不改变全局或其他区域，也不关闭本区域的曲线平滑。", "Does not affect global or other regions, and keeps curve smoothing active."));
    }
    if (m_localEdgeEnabled) m_localEdgeEnabled->setText(AppLang::tr("启用本区域描边 / 增强", "Enable Stroke / Enhance in Region"));
    if (m_localEdgeModeLabel) m_localEdgeModeLabel->setText(AppLang::tr("边缘模式", "Edge Mode"));
    setComboItems(m_localEdgeMode, {AppLang::tr("描边", "Stroke"), AppLang::tr("边缘增强", "Edge Enhance")});
    if (m_localEdgeUseMetal) m_localEdgeUseMetal->setText(AppLang::tr("使用金属勾线", "Use Metal Outline"));
    if (m_localEdgeExposeMetal) m_localEdgeExposeMetal->setText(AppLang::tr("裸露金属勾线", "Expose Metal Outline"));
    if (m_localEdgeWidthLabel) m_localEdgeWidthLabel->setText(AppLang::tr("金属勾线线宽", "Metal Outline Width"));
    if (m_localEdgeWidth) m_localEdgeWidth->setSuffix(AppLang::tr(" 像素", " px"));
    if (m_localEdgeSmoothLabel) m_localEdgeSmoothLabel->setText(AppLang::tr("曲线边缘平滑半径", "Curve Smooth Radius"));
    if (m_localEdgeSmoothRadius) {
        m_localEdgeSmoothRadius->setSuffix(AppLang::tr(" 像素", " px"));
        m_localEdgeSmoothRadius->setSpecialValueText(AppLang::tr("关闭", "Off"));
        m_localEdgeSmoothRadius->setToolTip(AppLang::tr("独立于本区域描边 / 增强，0 表示关闭平滑。", "Independent of stroke/enhance; 0 disables smoothing."));
    }
    if (m_meshExclude) {
        m_meshExclude->setText(AppLang::tr("关闭本区域网点渲染", "Disable Halftone in Region"));
        m_meshExclude->setToolTip(AppLang::tr("勾选后即使开启了全局网点，本区域也不做网点渲染（例如眼睛等细节）。", "Disables halftone rendering in this region even when global halftone is enabled (e.g., eyes)."));
    }
    if (m_meshEnabled) m_meshEnabled->setText(AppLang::tr("网孔灰度丝印（仅本区域）", "Halftone Silkscreen (Region Only)"));
    if (m_meshHintLabel) m_meshHintLabel->setText(AppLang::tr("按源图亮度生成带孔丝印：越亮越实，越暗孔越大；不改变原图。", "Generates halftone silkscreen by source brightness without altering the source."));
    if (m_meshShapeLabel) m_meshShapeLabel->setText(AppLang::tr("孔洞形状:", "Hole Shape:"));
    setComboItems(m_meshShape, {AppLang::tr("圆形孔洞", "Circle Holes"), AppLang::tr("方形孔洞", "Square Holes"), AppLang::tr("不规则圆点", "Irregular Dots"), AppLang::tr("不规则方块", "Irregular Squares")});
    if (m_meshArrangementLabel) m_meshArrangementLabel->setText(AppLang::tr("排列方式:", "Arrangement:"));
    setComboItems(m_meshArrangement, {AppLang::tr("自适应灰度", "Adaptive Grayscale"), AppLang::tr("网格排列", "Grid"), AppLang::tr("交错排列", "Staggered"), AppLang::tr("散乱排列", "Scattered")});
    if (m_meshPolarityLabel) m_meshPolarityLabel->setText(AppLang::tr("网点极性:", "Polarity:"));
    setComboItems(m_meshPolarity, {AppLang::tr("越亮越实心", "Brighter = Solid"), AppLang::tr("反转：越亮越透", "Inverted: Brighter = Open")});
    for (QSlider* ls : m_localRegionSliders) {
        if (ls) if (QLabel* lbl = ls->property("valueLabel").value<QLabel*>())
            lbl->setToolTip(AppLang::tr("点击可手动输入精确数值", "Click to enter an exact value"));
    }
    if (m_localRegionSliders[Regions::Gold]) {
        m_localRegionSliders[Regions::Gold]->setToolTip(AppLang::tr("拖到 -1：该区域全部开窗铺铜；拖到 360：该区域无金属（其他区域不受影响）", "Drag to -1: full copper & mask open; drag to 360: no metal (this region only)"));
    }
    if (m_localRegionSliders[Regions::Silk]) {
        m_localRegionSliders[Regions::Silk]->setToolTip(AppLang::tr("拖到 -1：该区域丝印全部触发；拖到 256：该区域丝印全部不触发（其他区域不受影响）", "Drag to -1: all silkscreen on; drag to 256: all silkscreen off (this region only)"));
    }
    if (m_localRegionSliders[Regions::Copper]) {
        m_localRegionSliders[Regions::Copper]->setToolTip(AppLang::tr("拖到 -1：该区域阻焊下铺铜全部触发；拖到 256：该区域全部不触发（其他区域不受影响）", "Drag to -1: all copper under mask on; drag to 256: all off (this region only)"));
    }
    for (QSlider* ms : {m_meshPitch, m_meshAngle, m_meshJitter, m_meshGrayMin, m_meshGrayMax, m_meshVariation}) {
        if (ms) if (QLabel* lbl = ms->property("valueLabel").value<QLabel*>())
            lbl->setToolTip(AppLang::tr("点击可手动输入精确数值", "Click to enter an exact value"));
    }

    refreshRegionUI();
    updateControlWidth();
}

QSlider* MainWindow::createSlider(QString title, int min, int max, int def, QVBoxLayout* layout) {
    QLabel *lbl = new QLabel(QString("%1: %2").arg(title).arg(def));
    lbl->setWordWrap(true);
    QSlider* s = new QSlider(Qt::Horizontal);
    s->setProperty("valueLabel", QVariant::fromValue(lbl));
    s->setProperty("titleZh", title);
    s->setRange(min, max);
    s->setValue(def);
    bindSliderLabelEdit(lbl, s);
    m_registeredSliders.append(s);
    layout->addWidget(lbl);
    layout->addWidget(s);
    connect(s, &QSlider::valueChanged, [=](int){
        updateSliderLabelText(s);
        if (m_isApplyingArgs) return;
        trackGlobalRegionSlider(s);
        if (m_origin.isNull()) {
            updateProcess();
        } else if (s->isSliderDown()) {
            // 鼠标拖动时只提交合并后的自适应预览；键盘等离散修改仍直接得到完整结果。
            m_progressiveRenderController.sliderValueChanged(m_origin.size());
        } else {
            updateProcess();
        }
    });
    connect(s, &QSlider::sliderPressed, this, [this, s]() {
        beginRegionSlider(s);
        if (!m_origin.isNull()) {
            m_progressiveRenderController.sliderPressed(m_origin.size());
        }
    });
    connect(s, &QSlider::sliderReleased, this, [this, s]() {
        endRegionSlider(s);
        if (!m_origin.isNull()) {
            // 松手后不等待固定延迟，按图片大小选择是否经过中间细化再恢复原图。
            m_progressiveRenderController.sliderReleased(m_origin.size());
        }
    });
    return s;
}

void MainWindow::updateProcess() {
    if (m_isApplyingArgs) return;
    refreshRegionUI();
    if (m_origin.isNull()) {
        if (!m_isApplyingArgs) syncArgsToJson();
        return;
    }

    // 非拖动修改直接建立新代次并生成可导出的全分辨率结果。
    processedOrigin = m_origin;
    const quint64 generation = m_progressiveRenderController.invalidate();
    renderAtSize(m_origin.size(), generation, true);
}

QImage MainWindow::renderOriginForSize(const QSize& targetSize) {
    // 目标尺寸与源图一致时直接返回原图，不参与缩放缓存（全分辨率阶段没有缩放开销）。
    if (targetSize == m_origin.size()) {
        // 原图已改变，旧的缩放缓存不再有效，主动丢弃以释放内存。
        m_cachedRenderOrigin = QImage();
        return m_origin;
    }

    // 缓存键 = 源图标识 + 目标尺寸：拖动期间目标尺寸几乎不变，
    // 复用同一张缩放图即可让 EdgeSharpener/ImageProcessor 的缓存命中。
    const quint64 sourceKey = m_origin.cacheKey();
    if (!m_cachedRenderOrigin.isNull()
        && m_cachedRenderOriginSourceKey == sourceKey
        && m_cachedRenderOrigin.size() == targetSize) {
        return m_cachedRenderOrigin;
    }

    // 源图或目标尺寸变化时重建缓存，并同步记录源图标识用于失效判断。
    m_cachedRenderOriginSourceKey = sourceKey;
    m_cachedRenderOrigin = m_origin.scaled(targetSize, Qt::IgnoreAspectRatio, m_previewSmooth ? Qt::SmoothTransformation : Qt::FastTransformation);
    return m_cachedRenderOrigin;
}

Regions::Mesh MainWindow::globalMesh() const
{
    Regions::Mesh mesh;
    mesh.enabled = check_globalMesh && check_globalMesh->isChecked();
    mesh.shape = combo_globalMeshShape ? combo_globalMeshShape->currentIndex() : 0;
    mesh.arrangement = combo_globalMeshArrangement ? combo_globalMeshArrangement->currentIndex() : 0;
    mesh.pitch = s_globalMeshPitch ? s_globalMeshPitch->value() : 8;
    mesh.angle = s_globalMeshAngle ? s_globalMeshAngle->value() : 0;
    mesh.jitter = s_globalMeshJitter ? s_globalMeshJitter->value() : 0;
    mesh.polarity = combo_globalMeshPolarity ? combo_globalMeshPolarity->currentIndex() : 0;
    mesh.variation = s_globalMeshVariation ? s_globalMeshVariation->value() : 0;
    mesh.grayMin = s_globalMeshGrayMin ? s_globalMeshGrayMin->value() : 0;
    mesh.grayMax = s_globalMeshGrayMax ? s_globalMeshGrayMax->value() : 100;
    return mesh;
}

void MainWindow::renderAtSize(const QSize& targetSize, quint64 generation, bool authoritative) {
    // 作用域计时：任何返回路径都会记录本帧耗时，供状态接口与性能排查使用。
    struct RenderTimerGuard {
        QElapsedTimer timer;
        qint64 *target;
        explicit RenderTimerGuard(qint64 *out) : target(out) { timer.start(); }
        ~RenderTimerGuard() { *target = timer.elapsed(); }
    } renderTimerGuard(&m_lastRenderMs);
    if (m_origin.isNull() || !targetSize.isValid() || targetSize.isEmpty()) {
        return;
    }

    // 预览只缩放临时输入和灯条副本，原图坐标与工程数据始终保持不变。
    const QImage renderOrigin = renderOriginForSize(targetSize);
    const QVector<LEDStrip> renderLedStrips = ProgressiveRendering::scaleLedStrips(
        m_ledStrips,
        m_origin.size(),
        renderOrigin.size());
    const qreal renderScale = qMin(
        static_cast<qreal>(renderOrigin.width()) / m_origin.width(),
        static_cast<qreal>(renderOrigin.height()) / m_origin.height());

    // 获取参数
    QString maskColorName = currentMaskColorKey();
    QString finishType = currentSurfaceFinishKey();
    bool isWhiteMask = (maskColorName == "白色");
    bool enableBareSubstrate = (check_bareSubstrateEnable && check_bareSubstrateEnable->isChecked());
    bool bareSubstrateUseGrayBinding = (radio_bareSubstrateGray && radio_bareSubstrateGray->isChecked());
    int bareSubstrateGrayMinPct = s_bareSubstrateGrayA ? s_bareSubstrateGrayA->value() : 0;
    int bareSubstrateGrayMaxPct = s_bareSubstrateGrayB ? s_bareSubstrateGrayB->value() : 0;
    int bareSubstrateColorSimilarityPct = s_bareSubstrateColorSimilarity ? s_bareSubstrateColorSimilarity->value() : 0;

    const Regions::Edge globalEdge = globalEdgeSettings();
    const QColor metalEdgeColor = m_imageProcessor.getMetalRenderColor(finishType);

    int goldThresh = s_gold->value();
    int silkThresh = s_silk->value();
    int transThresh = s_trans->value();
    const int radVal = qMax(1, qRound(s_ledRad->value() * renderScale));
    // 灯光开关只影响预览合成图，不改变生产层内容。
    const bool showOverlay = check_lightEnable
        && check_lightEnable->isChecked()
        && check_showLEDOverlay
        && check_showLEDOverlay->isChecked();

    // 使用 ImageProcessor 处理图像
    QImage imgCopper, imgMask, imgSilk, imgBottom, imgComp;

    Regions::RenderContext regionContext;
    const Regions::Parameters globals = globalRegionParameters();
    Regions::Mesh globalMeshSettings = globalMesh();
    // 全局网点让整张图都走区域通道（区域网点仍可在自己范围内覆盖）。
    const bool hasEdgeOverrides = std::any_of(m_regions.items.cbegin(), m_regions.items.cend(),
        [](const Regions::Region& region) { return region.edge.overrideGlobal || region.edge.excludeStroke; });
    const bool regional = m_regions.hasOffsets() || m_regions.hasMesh() || globalMeshSettings.enabled;
    const bool owned = regional || hasEdgeOverrides;
    regionContext.edges.insert(0, globalEdge);
    regionContext.parameters.insert(0, globals);
    if (owned) {
        regionContext.owners = m_regions.owners(renderOrigin.size());
        regionContext.revision = m_regions.revision;
        for (const Regions::Region& region : m_regions.items) {
            regionContext.parameters.insert(region.id, Regions::effective(globals, region));
            regionContext.edges.insert(region.id, region.edge.resolvedAgainst(globalEdge));
            Regions::Mesh scaledMesh = region.mesh.resolvedAgainst(globalMeshSettings);
            if (scaledMesh.enabled) scaledMesh.pitch = qMax(2, qRound(scaledMesh.pitch * renderScale));
            regionContext.meshes.insert(region.id, scaledMesh);
        }
        if (globalMeshSettings.enabled) {
            if (globalMeshSettings.pitch > 1) globalMeshSettings.pitch = qMax(2, qRound(globalMeshSettings.pitch * renderScale));
            regionContext.meshes.insert(0, globalMeshSettings);
        }
    }

    m_imageProcessor.processImage(
        renderOrigin,
        goldThresh,
        silkThresh,
        transThresh,
        s_copperDepth->value(),
        radVal,
        maskColorName,
        finishType,
        isWhiteMask,
        enableBareSubstrate,
        bareSubstrateUseGrayBinding,
        bareSubstrateGrayMinPct,
        bareSubstrateGrayMaxPct,
        bareSubstrateColorSimilarityPct,
        imgCopper,
        imgMask,
        imgSilk,
        imgBottom,
        imgComp,
        renderLedStrips,
        false,
        m_regions.hasOffsets() ? &regionContext : nullptr,
        nullptr,
        false
    );

    {
        // 同配置共享边缘掩码，在完整图像上检测，只写回对应区域。
        using EdgeKey = std::tuple<int, int, int, bool, int, bool>;
        QMap<EdgeKey, QSet<quint32>> groups;
        for (auto it = regionContext.edges.cbegin(); it != regionContext.edges.cend(); ++it) {
            const Regions::Edge& edge = it.value();
            if (!edge.enabled) continue;
            const Regions::Parameters params = regionContext.parameters.value(it.key(), globals);
            const int width = edge.useMetal && edge.mode == 0 ? qMax(1, qRound(edge.width * renderScale)) : 1;
            groups[{params[Regions::EdgeMin], params[Regions::EdgeMax], edge.mode, edge.useMetal,
                    width, edge.useMetal && edge.exposeMetal}].insert(it.key());
        }
        const quint32* owners = regionContext.owners.constData();
        for (auto group = groups.cbegin(); group != groups.cend(); ++group) {
            const auto [minimum, maximum, mode, useMetal, width, exposeMetal] = group.key();
            const auto edgeMode = mode == 0 ? EdgeSharpener::OperationMode::StrokeCanny : EdgeSharpener::OperationMode::EdgeEnhance;
            QImage edgeMask = m_edgeSharpener.buildEdgeMaskForImage(renderOrigin, edgeMode, minimum, maximum,
                m_edgePrefilterEnabled, m_edgePrefilterKernelSize, m_edgePrefilterSigma);
            if (width > 1) edgeMask = EdgeSharpener::thickenMask(edgeMask, width, m_edgeCorner);
            const bool allOwners = !owned || group.value().size() == regionContext.edges.size();
            auto belongs = [&](int x, int y) {
                return allOwners || group.value().contains(owners[qsizetype(y) * renderOrigin.width() + x]);
            };
            int w = qMin(edgeMask.width(), imgCopper.width());
            int h = qMin(edgeMask.height(), imgCopper.height());
            const QColor silkColor = m_imageProcessor.getSilkColor(maskColorName);

            if (useMetal) {
                // 将边缘反映或作为预览遮罩颜色覆盖（若未选择裸露铜则用浅色阻焊预览）
                QRgb metalRgb = metalEdgeColor.rgb();
                QColor maskColor = m_imageProcessor.getSolderMaskColor(maskColorName);
                QRgb previewMaskLight = maskColor.lighter(135).rgb();
                auto blendRgb = [](QRgb base, QRgb top, int topWeight255) -> QRgb {
                    int baseWeight255 = 255 - topWeight255;
                    return qRgb(
                        (qRed(base) * baseWeight255 + qRed(top) * topWeight255) / 255,
                        (qGreen(base) * baseWeight255 + qGreen(top) * topWeight255) / 255,
                        (qBlue(base) * baseWeight255 + qBlue(top) * topWeight255) / 255);
                };
                for (int y = 0; y < h; ++y) {
                    const uchar* em = (const uchar*)edgeMask.constScanLine(y);
                    QRgb *lineCopper = (QRgb*)imgCopper.scanLine(y);
                    QRgb *lineMask = (QRgb*)imgMask.scanLine(y);
                    QRgb *lineSilk = (QRgb*)imgSilk.scanLine(y);
                    QRgb *lineComp = (QRgb*)imgComp.scanLine(y);
                    for (int x = 0; x < w; ++x) {
                        if (em[x] > 0 && belongs(x, y)) {
                            const bool wasMetal = ((lineCopper[x] & 0xFFu) > 128u) && ((lineMask[x] & 0xFFu) > 128u);
                            // 金属勾线始终要反映到铜层
                            lineCopper[x] = 0xFFFFFFFF;

                            // 仅在“裸露金属勾线”被选中时改变阻焊/丝印
                            if (exposeMetal) {
                                lineSilk[x] = 0xFF000000; // 移除该位置的丝印
                                lineMask[x] = 0xFFFFFFFF; // 阻焊开窗以露出铜
                                // 露铜预览使用金属颜色
                                lineComp[x] = metalRgb;
                            } else if (!wasMetal) {
                                // 未露铜：避免在丝印/网点开窗处误变成沉金（原有沉金区域保持不变）
                                lineMask[x] = 0xFF000000;
                                // 未露铜：沿用“敷铜层较深”相同的浅色阻焊混合方式
                                lineComp[x] = blendRgb(lineComp[x], previewMaskLight, 170);
                            }
                        }
                    }
                }
            } else {
                // 将边缘作为丝印覆盖到 imgSilk 和 imgComp（避免被判为金属）
                int w2 = qMin(edgeMask.width(), imgSilk.width());
                int h2 = qMin(edgeMask.height(), imgSilk.height());
                for (int y = 0; y < h2; ++y) {
                    const uchar* em = (const uchar*)edgeMask.constScanLine(y);
                    QRgb *lineSilk = (QRgb*)imgSilk.scanLine(y);
                    QRgb *lineComp = (QRgb*)imgComp.scanLine(y);
                    for (int x = 0; x < w2; ++x) {
                        if (em[x] > 0 && belongs(x, y)) {
                            lineSilk[x] = 0xFFFFFFFF;
                            lineComp[x] = silkColor.rgb();
                        }
                    }
                }
            }
        }
    }

    // 曲线边缘：先按距离场把交界重画成平滑曲线（保留宏观直角），再交给小点清除收拾残留碎片。
    QMap<int, QSet<quint32>> smoothGroups;
    for (auto it = regionContext.edges.cbegin(); it != regionContext.edges.cend(); ++it)
        if (it.value().smoothRadius > 0)
            smoothGroups[qMax(1, qRound(it.value().smoothRadius * renderScale))].insert(it.key());
    QVector<QImage*> smoothLayers{&imgCopper, &imgMask, &imgSilk, &imgBottom};
    if (smoothGroups.size() == 1 && smoothGroups.first().size() == regionContext.edges.size()) {
        EdgeSmoother::apply(smoothLayers, &imgComp, smoothGroups.firstKey());
    } else if (!smoothGroups.isEmpty()) {
        const QVector<QImage> source{imgCopper, imgMask, imgSilk, imgBottom, imgComp};
        const QVector<QImage*> targets{&imgCopper, &imgMask, &imgSilk, &imgBottom, &imgComp};
        const quint32* owners = regionContext.owners.constData();
        QVector<quint8> allow(regionContext.owners.size());
        for (auto group = smoothGroups.cbegin(); group != smoothGroups.cend(); ++group) {
            QRect extent;
            const int width = renderOrigin.width();
            quint8* selected = allow.data();
            for (int y = 0; y < renderOrigin.height(); ++y) {
                int first = width, last = -1;
                const qsizetype row = qsizetype(y) * width;
                for (int x = 0; x < width; ++x) {
                    selected[row + x] = group.value().contains(owners[row + x]);
                    if (selected[row + x]) { first = qMin(first, x); last = x; }
                }
                if (last >= 0) extent |= QRect(first, y, last - first + 1, 1);
            }
            if (extent.isEmpty()) continue;
            // 距离场截断至 2r，模糊再读取 r 范围。额外保留 40 像素用于判断细线连通面积。
            const int halo = group.key() * 3 + 40;
            const QRect crop = extent.adjusted(-halo, -halo, halo, halo).intersected(renderOrigin.rect());
            QVector<quint8> croppedAllow(qsizetype(crop.width()) * crop.height());
            for (int y = 0; y < crop.height(); ++y)
                std::copy_n(selected + qsizetype(y + crop.y()) * width + crop.x(), crop.width(),
                    croppedAllow.data() + qsizetype(y) * crop.width());
            QVector<QImage> work;
            work.reserve(source.size());
            for (const QImage& image : source) work.append(image.copy(crop));
            QVector<QImage*> workLayers{&work[0], &work[1], &work[2], &work[3]};
            if (!EdgeSmoother::applyMasked(workLayers, &work[4], group.key(), croppedAllow)) continue;
            for (qsizetype i = 0; i < work.size(); ++i) {
                for (int y = extent.top(); y <= extent.bottom(); ++y) {
                    QRgb* dst = reinterpret_cast<QRgb*>(targets[i]->scanLine(y));
                    const QRgb* src = reinterpret_cast<const QRgb*>(work[i].constScanLine(y - crop.y()));
                    const quint8* row = selected + qsizetype(y) * width;
                    for (int x = extent.left(); x <= extent.right(); ++x)
                        if (row[x]) dst[x] = src[x - crop.x()];
                }
            }
        }
    }

    // 细碎小点：在铜/阻焊/丝印/底层与合成预览上做连通域面积过滤，
    // 用周围包裹的颜色回填，避免小噪点在导出图里残留。
    // 全局复选框只管全局面积；某个区域单独设置了面积时，即使全局关闭也按区域生效。
    const bool globalSpeckEnabled = check_speckEnable && check_speckEnable->isChecked();
    const int globalSpeckArea = (globalSpeckEnabled && s_speckArea) ? s_speckArea->value() : 0;
    auto scaleSpeckArea = [renderScale](int area) -> int {
        return area > 0 ? qMax(1, qRound(area * renderScale * renderScale)) : 0;
    };
    if (regional) {
        Regions::RenderContext speckContext;
        speckContext.owners = regionContext.owners;
        speckContext.revision = regionContext.revision;
        bool anySpeck = globalSpeckArea > 0;
        Regions::Parameters gParams = regionContext.parameters.value(0);
        gParams[Regions::Speck] = scaleSpeckArea(globalSpeckArea);
        speckContext.parameters.insert(0, gParams);
        for (const Regions::Region& region : m_regions.items) {
            const int rawArea = region.offsets[Regions::Speck] != 0
                ? regionContext.parameters.value(region.id)[Regions::Speck]
                : globalSpeckArea;
            if (rawArea > 0) anySpeck = true;
            Regions::Parameters rParams = regionContext.parameters.value(region.id);
            rParams[Regions::Speck] = scaleSpeckArea(rawArea);
            speckContext.parameters.insert(region.id, rParams);
        }
        if (anySpeck) {
            SpeckFilter::Options speckOptions;
            speckOptions.globalMinArea = scaleSpeckArea(globalSpeckArea);
            speckOptions.regions = &speckContext;
            QVector<QImage*> speckLayers{&imgCopper, &imgMask, &imgSilk, &imgBottom};
            SpeckFilter::apply(speckLayers, &imgComp, speckOptions);
        }
    } else if (globalSpeckArea > 0) {
        SpeckFilter::Options speckOptions;
        speckOptions.globalMinArea = scaleSpeckArea(globalSpeckArea);
        QVector<QImage*> speckLayers{&imgCopper, &imgMask, &imgSilk, &imgBottom};
        SpeckFilter::apply(speckLayers, &imgComp, speckOptions);
    }

    // 网点系统在边缘操作（金属勾线）、曲线边缘、细碎小点清理之后统一执行：
    // 1. 严格跳过所有裸露金属（基础沉金 + 金属勾线 + 平滑后金属线）与裸露基材，绝不产生金属色网点；
    // 2. 避免曲线平滑与细碎小点把网点融进金属勾线或误清除网点。
    if (globalMeshSettings.enabled || m_regions.hasMesh()) {
        m_imageProcessor.applyHalftone(
            renderOrigin,
            maskColorName,
            isWhiteMask,
            silkThresh,
            owned ? &regionContext : nullptr,
            globalMeshSettings.enabled ? &globalMeshSettings : nullptr,
            imgCopper,
            imgMask,
            imgSilk,
            imgComp);
    }

    // 所有阶段先写入预览层；只有原图阶段才会复制到可导出的生产层。
    QMap<QString, QImage> renderedLayers;
    // 最终生产层尚未反色，白色分别表示铜存在与阻焊开窗。
    if (finishType.contains(QStringLiteral("沉金"))) {
        m_enigPixels = 0;
        m_enigTotalPixels = quint64(imgCopper.width()) * quint64(imgCopper.height());
        for (int y = 0; y < imgCopper.height(); ++y) {
            const QRgb* copper = reinterpret_cast<const QRgb*>(imgCopper.constScanLine(y));
            const QRgb* mask = reinterpret_cast<const QRgb*>(imgMask.constScanLine(y));
            for (int x = 0; x < imgCopper.width(); ++x)
                m_enigPixels += (qGray(copper[x]) > 128 && qGray(mask[x]) > 128);
        }
        m_enigAuthoritative = authoritative;
        const double ratio = m_enigTotalPixels ? 100.0 * double(m_enigPixels) / double(m_enigTotalPixels) : 0.0;
        m_enigRatioLabel->setText(AppLang::tr("沉金比例为：%1%", "ENIG Ratio: %1%").arg(ratio, 0, 'f', 2));
    }
m_layerGenerator.generateLayers(imgCopper, imgMask, imgSilk, imgBottom, renderedLayers);

    /*
    // 更新 UI 显示
    auto setScaled = [this](QLabel* label, const QImage& img) {
        if (img.isNull() || label->size().isEmpty()) return;
        label->setPixmap(QPixmap::fromImage(img).scaled(label->size(), Qt::KeepAspectRatio, m_previewSmooth ? Qt::SmoothTransformation : Qt::FastTransformation));
    };
    */
    // 叠加灯光与范围（如果启用），并在渲染时尊重敷铜与底层透光遮挡规则
    if (showOverlay) {
        m_ledLayoutEngine.renderCompositeWithLEDs(
            imgComp,
            renderLedStrips,
            radVal,
            imgCopper,
            imgBottom,
            showOverlay,
            s_ledIntensity->value(),
            showOverlay
        );
    }
    m_previewComposite = imgComp;
    m_previewLayers = renderedLayers;
    updateCompositePreview(m_previewComposite);
    updateLayerPreview(l_copper, m_previewLayers["Top_Copper"], m_layerPreviewStates[l_copper]);
    updateLayerPreview(l_mask, m_previewLayers["Top_Mask"], m_layerPreviewStates[l_mask]);
    updateLayerPreview(l_silk, m_previewLayers["Top_Silk"], m_layerPreviewStates[l_silk]);
    updateLayerPreview(l_bottom, m_previewLayers["Bottom_Mask"], m_layerPreviewStates[l_bottom]);

    if (authoritative && renderOrigin.size() == m_origin.size()) {
        // 只在完整阶段更新导出层和参数文件，避免保存到过渡帧或频繁写磁盘。
        m_layers = renderedLayers;
        m_fullResolutionGeneration = generation;
        if (!m_isApplyingArgs) syncArgsToJson();
    }
}

void MainWindow::clampPreviewPan(QLabel* label, const QImage& img, PreviewState& state) {
    if (!label || img.isNull() || label->size().isEmpty()) {
        state.pan = QPointF(0, 0);
        return;
    }

    const QSize labelSize = label->size();
    const QRectF r = calcPreviewRect(labelSize, img.size(), state.zoom, QPointF(0, 0));
    const double maxPanX = qMax(0.0, (r.width() - labelSize.width()) * 0.5);
    const double maxPanY = qMax(0.0, (r.height() - labelSize.height()) * 0.5);
    state.pan.setX(qBound(-maxPanX, state.pan.x(), maxPanX));
    state.pan.setY(qBound(-maxPanY, state.pan.y(), maxPanY));
}

void MainWindow::updateLayerPreview(QLabel* label, const QImage& img, PreviewState& state) {
    if (!label || img.isNull() || label->size().isEmpty()) return;

    clampPreviewPan(label, img, state);
    const QSize labelSize = label->size();
    const QRectF targetRect = calcPreviewRect(labelSize, img.size(), state.zoom, state.pan);

    QPixmap canvas(labelSize);
    canvas.fill(QColor(26, 26, 26));

    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, m_previewSmooth);
    painter.drawImage(targetRect, img);
    paintRegionOverlay(painter, targetRect);
    painter.end();

    label->setPixmap(canvas);
}

// 恢复：主预览的 clamp 与 渲染、以及 mapLabelToImage 与若干对话框/操作实现
void MainWindow::clampPreviewPan() {
    if (m_previewComposite.isNull() || !l_composite || l_composite->size().isEmpty()) {
        m_previewPan = QPointF(0, 0);
        return;
    }

    const QSize labelSize = l_composite->size();
    const QSize imgSize = m_previewComposite.size();
    const QRectF r = calcPreviewRect(labelSize, imgSize, m_previewZoom, QPointF(0, 0));

    const double maxPanX = qMax(0.0, (r.width() - labelSize.width()) * 0.5);
    const double maxPanY = qMax(0.0, (r.height() - labelSize.height()) * 0.5);
    m_previewPan.setX(qBound(-maxPanX, m_previewPan.x(), maxPanX));
    m_previewPan.setY(qBound(-maxPanY, m_previewPan.y(), maxPanY));
}

void MainWindow::updateCompositePreview(const QImage& img) {
    if (!l_composite || img.isNull() || l_composite->size().isEmpty()) return;

    clampPreviewPan();
    const QSize labelSize = l_composite->size();
    const QRectF targetRect = calcPreviewRect(labelSize, img.size(), m_previewZoom, m_previewPan);

    QPixmap canvas(labelSize);
    canvas.fill(QColor(26, 26, 26));

    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, m_previewSmooth);
    painter.drawImage(targetRect, img);
    paintRegionOverlay(painter, targetRect);
    painter.end();

    l_composite->setPixmap(canvas);
}

bool MainWindow::mapLabelToImage(const QPoint& labelPos, QPoint& imgPos) const {
    if (m_previewComposite.isNull() || processedOrigin.isNull()
        || !l_composite || l_composite->size().isEmpty()) return false;

    const QRectF drawRect = calcPreviewRect(l_composite->size(), m_previewComposite.size(), m_previewZoom, m_previewPan);
    if (!drawRect.contains(QPointF(labelPos))) return false;

    const double nx = (labelPos.x() - drawRect.left()) / drawRect.width();
    const double ny = (labelPos.y() - drawRect.top()) / drawRect.height();
    // 低分辨率预览中的鼠标位置仍要映射回原图坐标，供 LED 工程数据使用。
    const int x = qBound(
        0,
        static_cast<int>(std::floor(nx * processedOrigin.width())),
        processedOrigin.width() - 1);
    const int y = qBound(
        0,
        static_cast<int>(std::floor(ny * processedOrigin.height())),
        processedOrigin.height() - 1);
    imgPos = QPoint(x, y);
    return true;
}

void MainWindow::autoSuggestLEDs() {
    if (processedOrigin.isNull()) return;

    int targetCount = s_autoSense->value();
    if (targetCount <= 0) {
        m_ledStrips.clear();
        updateProcess();
        return;
    }

    m_ledStrips = m_ledLayoutEngine.autoSuggestLEDs(
        processedOrigin,
        targetCount,
        s_ledRad->value()
    );

    updateProcess();
}

void MainWindow::openFilterPreprocessDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle(AppLang::tr("滤波预处理", "Prefilter Settings"));

    QVBoxLayout *layout = new QVBoxLayout(&dlg);

    QCheckBox *enableCheck = new QCheckBox(AppLang::tr("是否开启图片预滤波（会消除噪点和部分细节）", "Enable Gaussian prefilter (reduces noise and fine detail)"));
    enableCheck->setChecked(m_edgePrefilterEnabled);
    layout->addWidget(enableCheck);

    QLabel *kernelLabel = new QLabel;
    QSlider *kernelSlider = new QSlider(Qt::Horizontal);
    kernelSlider->setRange(3, 7);
    kernelSlider->setSingleStep(2);
    kernelSlider->setPageStep(2);
    kernelSlider->setTickInterval(2);
    kernelSlider->setTickPosition(QSlider::TicksBelow);
    kernelSlider->setValue(m_edgePrefilterKernelSize);
    kernelSlider->setProperty("titleZh", QStringLiteral("高斯模糊矩阵大小"));
    kernelSlider->setProperty("titleEn", QStringLiteral("Gaussian Kernel Size"));
    kernelSlider->setProperty("valueLabel", QVariant::fromValue(kernelLabel));
    bindSliderLabelEdit(kernelLabel, kernelSlider);
    layout->addWidget(kernelLabel);
    layout->addWidget(kernelSlider);

    auto updateKernelLabel = [this, kernelLabel, kernelSlider](int) {
        updateSliderLabelText(kernelSlider);
        Q_UNUSED(kernelLabel);
    };

    auto snapOddKernel = [kernelSlider, updateKernelLabel](int v) {
        int snapped = v;
        if ((snapped % 2) == 0) {
            snapped = (snapped >= 5) ? (snapped + 1) : (snapped - 1);
        }
        snapped = qBound(3, snapped, 7);
        if (snapped != v) {
            QSignalBlocker blocker(kernelSlider);
            kernelSlider->setValue(snapped);
        }
        updateKernelLabel(snapped);
    };

    connect(kernelSlider, &QSlider::valueChanged, &dlg, snapOddKernel);
    connect(enableCheck, &QCheckBox::toggled, kernelSlider, &QWidget::setEnabled);
    kernelSlider->setEnabled(enableCheck->isChecked());
    updateKernelLabel(kernelSlider->value());

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() == QDialog::Accepted) {
        m_edgePrefilterEnabled = enableCheck->isChecked();
        m_edgePrefilterKernelSize = kernelSlider->value();
        updateProcess();
    }
}

void MainWindow::openDouglasPeuckerDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle(AppLang::tr("道格拉斯-普克设置", "Douglas-Peucker Settings"));

    QVBoxLayout *layout = new QVBoxLayout(&dlg);

    QCheckBox *enableCheck = new QCheckBox(AppLang::tr("启用道格拉斯-普克抽稀", "Enable Douglas-Peucker Simplification"));
    enableCheck->setChecked(m_dpEnabled);
    layout->addWidget(enableCheck);

    QHBoxLayout *tolLay = new QHBoxLayout;
    QLabel *tolLabel = new QLabel(AppLang::tr("抽稀容忍度 (epsilon):", "Tolerance (epsilon):"));
    QDoubleSpinBox *tolSpin = new QDoubleSpinBox;
    tolSpin->setRange(0.0, 1000.0);
    tolSpin->setDecimals(3);
    tolSpin->setSingleStep(0.1);
    tolSpin->setValue(m_dpTolerance);
    tolLay->addWidget(tolLabel);
    tolLay->addWidget(tolSpin);
    layout->addLayout(tolLay);

    QHBoxLayout *widthLay = new QHBoxLayout;
    QLabel *wLabel = new QLabel(AppLang::tr("抽稀后重绘线宽 (像素):", "Redraw Line Width (px):"));
    QSpinBox *wSpin = new QSpinBox;
    wSpin->setRange(1, 50);
    wSpin->setSingleStep(1);
    wSpin->setValue(m_dpLineWidth);
    widthLay->addWidget(wLabel);
    widthLay->addWidget(wSpin);
    layout->addLayout(widthLay);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() == QDialog::Accepted) {
        m_dpEnabled = enableCheck->isChecked();
        m_dpTolerance = tolSpin->value();
        if (m_dpTolerance < 0.0) m_dpTolerance = 0.0;
        m_dpLineWidth = wSpin->value();
        if (m_dpLineWidth < 1) m_dpLineWidth = 1;
        updateProcess();
    }
}

void MainWindow::openStrokeAdvancedDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle(AppLang::tr("描边高级设置", "Stroke Advanced Settings"));
    QVBoxLayout *layout = new QVBoxLayout(&dlg);

    QLabel *hint = new QLabel(AppLang::tr(
        "圆角/倒角只影响“描边 + 使用金属”的勾线拐角：100% 为圆角，0% 接近直角。",
        "Corner rounding affects 'Stroke + Use Metal' corners: 100% = round, 0% = sharp/bevel."));
    hint->setWordWrap(true);
    layout->addWidget(hint);

    QLabel *cornerLabel = new QLabel;
    QSlider *cornerSlider = new QSlider(Qt::Horizontal);
    cornerSlider->setRange(0, 100);
    cornerSlider->setValue(qBound(0, m_edgeCorner, 100));
    cornerSlider->setProperty("titleZh", QStringLiteral("圆角/倒角 (%)"));
    cornerSlider->setProperty("titleEn", QStringLiteral("Corner Rounding (%)"));
    cornerSlider->setProperty("valueLabel", QVariant::fromValue(cornerLabel));
    bindSliderLabelEdit(cornerLabel, cornerSlider);
    auto updateCornerLabel = [cornerLabel, cornerSlider]() {
        cornerLabel->setText(AppLang::tr("圆角/倒角: %1%", "Corner Rounding: %1%").arg(cornerSlider->value()));
    };
    connect(cornerSlider, &QSlider::valueChanged, &dlg, [updateCornerLabel](int) { updateCornerLabel(); });
    updateCornerLabel();
    layout->addWidget(cornerLabel);
    layout->addWidget(cornerSlider);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() == QDialog::Accepted) {
        m_edgeCorner = cornerSlider->value();
        updateProcess();
    }
}

bool MainWindow::handleLayerPreviewEvent(QLabel* label, QEvent* event, const QImage& img, PreviewState& state) {
    if (!label || img.isNull()) return false;

    if (event->type() == QEvent::Wheel) {
        QWheelEvent* we = static_cast<QWheelEvent*>(event);
        const int delta = we->angleDelta().y();
        if (delta == 0) return true;

        const double factor = std::pow(1.12, delta / 120.0);
        const double oldZoom = state.zoom;
        const double newZoom = qBound(0.2, oldZoom * factor, 8.0);
        if (std::abs(newZoom - oldZoom) < 1e-6) return true;

        // Qt 6 使用浮点坐标 position()；保留 Qt 5 分支以兼容原项目工具链。
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const QPoint cursorPos = we->position().toPoint();
#else
        const QPoint cursorPos = we->pos();
#endif
        const QRectF oldRect = calcPreviewRect(label->size(), img.size(), oldZoom, state.pan);
        state.zoom = newZoom;

        if (oldRect.contains(QPointF(cursorPos))) {
            const double u = (cursorPos.x() - oldRect.left()) / oldRect.width();
            const double v = (cursorPos.y() - oldRect.top()) / oldRect.height();
            const QRectF newRect = calcPreviewRect(label->size(), img.size(), state.zoom, state.pan);
            const QPointF mapped(newRect.left() + u * newRect.width(), newRect.top() + v * newRect.height());
            state.pan += QPointF(cursorPos.x() - mapped.x(), cursorPos.y() - mapped.y());
        }

        clampPreviewPan(label, img, state);
        updateLayerPreview(label, img, state);
        return true;
    }

    if (event->type() == QEvent::MouseButtonPress) {
        QMouseEvent* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::MiddleButton || me->button() == Qt::RightButton) {
            state.isPanning = true;
            state.lastPanPos = me->pos();
            label->setCursor(Qt::ClosedHandCursor);
            return true;
        }
    }

    if (event->type() == QEvent::MouseMove && state.isPanning) {
        QMouseEvent* me = static_cast<QMouseEvent*>(event);
        const QPoint delta = me->pos() - state.lastPanPos;
        state.lastPanPos = me->pos();
        state.pan += QPointF(delta.x(), delta.y());
        clampPreviewPan(label, img, state);
        updateLayerPreview(label, img, state);
        return true;
    }

    if (event->type() == QEvent::MouseButtonRelease) {
        QMouseEvent* me = static_cast<QMouseEvent*>(event);
        if ((me->button() == Qt::MiddleButton || me->button() == Qt::RightButton) && state.isPanning) {
            state.isPanning = false;
            label->unsetCursor();
            return true;
        }
    }

    return false;
}

bool MainWindow::eventFilter(QObject *obj, QEvent *event) {
    if (m_controlScroll && (obj == m_controlScroll || obj == m_controlScroll->widget()) &&
        (event->type() == QEvent::FontChange || event->type() == QEvent::ApplicationFontChange || event->type() == QEvent::LayoutRequest) && !m_controlWidthQueued) {
        m_controlWidthQueued = true;
        QTimer::singleShot(0, this, [this]() { m_controlWidthQueued = false; updateControlWidth(); });
    }
    if (obj == this && event->type() == QEvent::WindowDeactivate) cancelRegionGesture();
    if (QLabel* label = qobject_cast<QLabel*>(obj)) {
        if ((label == l_composite || m_layerPreviewKeys.contains(label)) && handleRegionEvent(label, event)) return true;
        if (event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                if (QSlider* slider = qobject_cast<QSlider*>(label->property("targetSlider").value<QObject*>())) {
                    openInlineSliderEditor(label, slider);
                    return true;
                }
            }
        }
    }
    // 可折叠分组框：点击标题区展开/收起（带动画）
    if (event->type() == QEvent::MouseButtonPress) {
        QGroupBox *gb = qobject_cast<QGroupBox*>(obj);
        if (gb && m_collapsibleGroups.contains(gb)) {
            QMouseEvent *me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                QStyleOptionGroupBox opt;
                opt.initFrom(gb);
                opt.text = gb->title();
                QRect labelRect = gb->style()->subControlRect(QStyle::CC_GroupBox, &opt, QStyle::SC_GroupBoxLabel, gb);
                // 标题带内点击才触发，避免误触内容区
                if (me->pos().y() <= qMax(labelRect.isValid() ? labelRect.bottom() : 0, 30)) {
                    QCheckBox *cb = m_groupToggleCheckbox.value(gb, nullptr);
                    if (cb) {
                        cb->toggle();
                    } else {
                        QWidget *content = m_collapsibleGroups.value(gb, nullptr);
                        if (content) toggleContent(content, content->isHidden());
                    }
                    return true;
                }
            }
        }
    }
    if (obj == l_composite && !processedOrigin.isNull()) {
        if (event->type() == QEvent::Wheel) {
            QWheelEvent *we = static_cast<QWheelEvent*>(event);
            const int delta = we->angleDelta().y();
            if (delta == 0 || m_previewComposite.isNull()) return true;

            const double factor = std::pow(1.12, delta / 120.0);
            const double oldZoom = m_previewZoom;
            const double newZoom = qBound(0.2, oldZoom * factor, 8.0);
            if (std::abs(newZoom - oldZoom) < 1e-6) return true;

            // 主预览与图层预览采用相同的 Qt 5/Qt 6 鼠标坐标兼容逻辑。
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
            const QPoint cursorPos = we->position().toPoint();
#else
            const QPoint cursorPos = we->pos();
#endif
            const QRectF oldRect = calcPreviewRect(l_composite->size(), m_previewComposite.size(), oldZoom, m_previewPan);

            m_previewZoom = newZoom;

            if (oldRect.contains(QPointF(cursorPos))) {
                const double u = (cursorPos.x() - oldRect.left()) / oldRect.width();
                const double v = (cursorPos.y() - oldRect.top()) / oldRect.height();
                const QRectF newRect = calcPreviewRect(l_composite->size(), m_previewComposite.size(), m_previewZoom, m_previewPan);
                const QPointF mapped(newRect.left() + u * newRect.width(), newRect.top() + v * newRect.height());
                m_previewPan += QPointF(cursorPos.x() - mapped.x(), cursorPos.y() - mapped.y());
            }

            clampPreviewPan();
            updateCompositePreview(m_previewComposite);
            return true;
        }

        if (event->type() == QEvent::MouseButtonPress) {
            QMouseEvent *me = static_cast<QMouseEvent*>(event);

            if (me->button() == Qt::MiddleButton || me->button() == Qt::RightButton) {
                m_isPanningPreview = true;
                m_lastPanPos = me->pos();
                l_composite->setCursor(Qt::ClosedHandCursor);
                return true;
            }

            if (me->button() == Qt::LeftButton) {
                QPoint imgPos;
                if (mapLabelToImage(me->pos(), imgPos)) {
                    if (!m_isPlacing) {
                        m_pendingStart = imgPos;
                        m_isPlacing = true;
                    } else {
                        LEDStrip s;
                        s.start = m_pendingStart;
                        s.end = imgPos;
                        s.radius = s_ledRad->value();
                        s.color = processedOrigin.pixelColor(imgPos.x(), imgPos.y());
                        if (s.color.value() < 50) s.color = Qt::white;

                        m_ledStrips.append(s);
                        m_isPlacing = false;
                        updateProcess();
                    }
                }
                return true;
            }
        }

        if (event->type() == QEvent::MouseMove && m_isPanningPreview) {
            QMouseEvent *me = static_cast<QMouseEvent*>(event);
            const QPoint delta = me->pos() - m_lastPanPos;
            m_lastPanPos = me->pos();
            m_previewPan += QPointF(delta.x(), delta.y());
            clampPreviewPan();
            updateCompositePreview(m_previewComposite);
            return true;
        }

        if (event->type() == QEvent::MouseButtonRelease) {
            QMouseEvent *me = static_cast<QMouseEvent*>(event);
            if ((me->button() == Qt::MiddleButton || me->button() == Qt::RightButton) && m_isPanningPreview) {
                m_isPanningPreview = false;
                l_composite->unsetCursor();
                return true;
            }
        }
    }

    QLabel* label = qobject_cast<QLabel*>(obj);
    if (label && m_layerPreviewKeys.contains(label) && !m_previewLayers.isEmpty()) {
        const QString key = m_layerPreviewKeys.value(label);
        if (m_previewLayers.contains(key)) {
            // 缩放和平移始终作用于当前可见阶段，不读取可能仍是旧代次的生产层。
            return handleLayerPreviewEvent(label, event, m_previewLayers.value(key), m_layerPreviewStates[label]);
        }
    }
    return QMainWindow::eventFilter(obj, event);
}

// --- 加载与导出 ---
void MainWindow::loadAndProcess() {
    QString f = QFileDialog::getOpenFileName(this, AppLang::tr("选择图片", "Select Image"), "", "Images (*.png *.jpg *.jpeg *.bmp *.gif *.webp)");
    if (f.isEmpty()) return;

    if (!loadImageFromPath(f, false)) return;
}

void MainWindow::saveProject() {
    if (m_tempImagePath.isEmpty() || !QFile::exists(m_tempImagePath)) {
        QMessageBox::warning(this, AppLang::tr("保存失败", "Save Failed"), AppLang::tr("请先导入图片，再保存工程。", "Please import an image before saving the project."));
        return;
    }

    QString pcblgPath = QFileDialog::getSaveFileName(this, AppLang::tr("保存工程", "Save Project"), "", "PCB Lightgraph Project (*.pcblg)");
    if (pcblgPath.isEmpty()) return;
    if (!pcblgPath.endsWith(".pcblg", Qt::CaseInsensitive)) pcblgPath += ".pcblg";

    syncArgsToJson();
    if (!saveProjectToBlg(pcblgPath)) {
        QMessageBox::warning(this, AppLang::tr("保存失败", "Save Failed"), AppLang::tr("工程打包失败，请检查目录权限或路径。", "Failed to package project. Check directory permissions or path."));
        return;
    }

    QMessageBox::information(this, AppLang::tr("保存成功", "Saved"), AppLang::tr("工程已保存为 .pcblg 文件。", "Project saved as .pcblg file."));
}

void MainWindow::importProject() {
    QString pcblgPath = QFileDialog::getOpenFileName(this, AppLang::tr("导入工程", "Open Project"), "", "PCB Lightgraph Project (*.pcblg)");
    if (pcblgPath.isEmpty()) return;

    if (!importProjectFromBlg(pcblgPath)) {
        QMessageBox::warning(this, AppLang::tr("导入失败", "Import Failed"), AppLang::tr("无法导入工程，请确认 .pcblg 文件有效。", "Unable to import project. Please verify the .pcblg file."));
        return;
    }

    QMessageBox::information(this, AppLang::tr("导入成功", "Imported"), AppLang::tr("工程已加载。", "Project loaded."));
}

// --- 加载与导出 ---
bool MainWindow::loadImageFromPath(const QString& filePath, bool alreadyInTemp) {
    if (filePath.isEmpty()) return false;

    // 根据二进制头判断真实格式，防止因错误后缀引起的误导
    QString actualExt = detectImageExtensionFromContent(filePath);
    QString providedExt = QFileInfo(filePath).suffix().toLower();
    if (!actualExt.isEmpty() && !providedExt.isEmpty() && actualExt != providedExt) {
        QMessageBox::warning(this, "Warning",
            QString("[Warning] 此图片格式应为.%1而非.%2\n本程序兼容，但请修改").arg(actualExt).arg(providedExt));
    }

    initTempWorkspace();

    QString sourcePath = filePath;
    if (!alreadyInTemp) {
        QString ext = actualExt.isEmpty() ? providedExt : actualExt;
        if (ext.isEmpty()) ext = QStringLiteral("png");

        const QString tempImageTarget = QDir(m_tempDirPath).filePath(QString("source.%1").arg(ext));
        cleanupTempImages(tempImageTarget);

        if (QFile::exists(tempImageTarget)) QFile::remove(tempImageTarget);
        if (!QFile::copy(filePath, tempImageTarget)) {
            QMessageBox::warning(this, "加载失败", "复制图片到 temp 目录失败。 ");
            return false;
        }
        sourcePath = tempImageTarget;
    } else {
        cleanupTempImages(sourcePath);
    }

    // 先读取尺寸做预判，避免一次性解码过大图片导致卡死/闪退
    QImageReader reader(sourcePath);
    reader.setAutoTransform(true);

    if (!reader.canRead()) {
        if (!actualExt.isEmpty()) {
            QByteArray fmt = actualExt.toLatin1();
            if (fmt == "jpg") fmt = "jpeg";
            reader.setFormat(fmt);
        }
        if (!reader.canRead()) {
            QMessageBox::warning(this, "加载失败", QString("无法读取图片文件：%1").arg(reader.errorString()));
            return false;
        }
    }

    const QSize srcSize = reader.size();
    if (srcSize.isValid() && !srcSize.isEmpty()) {
        const qint64 maxPixels = getMaxImportPixels();
        const qint64 srcPixels = static_cast<qint64>(srcSize.width()) * static_cast<qint64>(srcSize.height());
        if (srcPixels >= maxPixels) {
            QSize targetSize = scaleDownToPixelLimit(srcSize, maxPixels);
            if (targetSize.isValid() && !targetSize.isEmpty() && targetSize != srcSize) {
                reader.setScaledSize(targetSize);
                QMessageBox::information(
                    this,
                    "提示",
                    QString("图片像素数过大（%1 x %2 = %3），已自动按比例缩放到低于 %4 像素后导入。\n如需完整分辨率，请先在外部软件缩小图片。")
                        .arg(srcSize.width())
                        .arg(srcSize.height())
                        .arg(srcPixels)
                        .arg(maxPixels));
            }
        }
    }

    QImage loaded = reader.read();
    if (loaded.isNull()) {
        QMessageBox::warning(this, "加载失败", QString("无法读取图片文件：%1").arg(reader.errorString()));
        return false;
    }

    cancelRegionGesture(); m_sliderBefore.reset(); m_historySlider.clear();
    const bool preserveRegions = alreadyInTemp && loaded.size() == m_origin.size();
    const bool changedRegionSize = alreadyInTemp && !preserveRegions && !m_regions.items.isEmpty();
    if (preserveRegions) { m_regions.clearHistory(); ++m_regions.revision; }
    else m_regions.clear(loaded.size());
    m_origin = loaded.convertToFormat(QImage::Format_RGB32);
    if (changedRegionSize) QMessageBox::information(this, AppLang::tr("区域已清空", "Regions Cleared"), AppLang::tr("图片尺寸改变，已清空区域与局部调整。", "Image size changed; regions and local overrides have been cleared."));
    // 源图更换后立即作废旧缩放缓存，避免残留上一张图的预览输入导致串图。
    m_cachedRenderOrigin = QImage();
    m_cachedRenderOriginSourceKey = 0;
    m_tempImagePath = sourcePath;
    m_previewZoom = 1.0;
    m_previewPan = QPointF(0, 0);
    m_isPanningPreview = false;
    btn_export->setEnabled(true);
    if (action_exportLayers) action_exportLayers->setEnabled(true);
    m_tempImageMTimeMs = fileStampMs(QFileInfo(m_tempImagePath));
    m_tempImageSize = QFileInfo(m_tempImagePath).size();
    m_ledStrips.clear();
    updateProcess();
    syncArgsToJson();
    return true;
}

void MainWindow::initTempWorkspace() {
    // 改动：临时工作目录从固定的 temp/ 改为按进程隔离的 temp/<PID>/。
    // 原因：原实现所有实例共用同一个 temp 目录与固定的 source.*/args.json 文件名，
    //       多实例同时运行时会发生互相删图、互相覆盖参数、自动重载串图等问题；
    // 目的：每个实例使用独立的临时目录，互不干扰，彻底隔离导入/编辑/保存的副作用。
    if (m_tempDirPath.isEmpty()) {
        m_tempDirPath = QDir(QCoreApplication::applicationDirPath())
                            .filePath(QString("temp/%1").arg(QCoreApplication::applicationPid()));
    }
    QDir tempDir(m_tempDirPath);
    if (!tempDir.exists()) {
        tempDir.mkpath(".");
    }
    m_tempArgsPath = tempDir.filePath("args.json");
}

void MainWindow::cleanupTempImages(const QString& keepImagePath) {
    initTempWorkspace();

    const QString keepAbs = keepImagePath.isEmpty() ? QString() : QFileInfo(keepImagePath).absoluteFilePath();
    QDir dir(m_tempDirPath);
    const QFileInfoList files = dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo& fi : files) {
        const QString ext = fi.suffix().toLower();
        if (!isSupportedImageExtension(ext)) continue;

        const QString currentAbs = fi.absoluteFilePath();
        if (!keepAbs.isEmpty() && QString::compare(currentAbs, keepAbs, Qt::CaseInsensitive) == 0) {
            continue;
        }
        QFile::remove(currentAbs);
        if (QString::compare(m_tempImagePath, currentAbs, Qt::CaseInsensitive) == 0) {
            m_tempImagePath.clear();
        }
    }
}

QString MainWindow::resolveCurrentTempImagePath() const {
    if (m_tempDirPath.isEmpty()) return QString();

    const QString tempDirAbs = QDir(m_tempDirPath).absolutePath();
    const QString tempName = QFileInfo(m_tempImagePath).fileName();
    if (!tempName.isEmpty()) {
        const QString tempPath = QDir(tempDirAbs).filePath(tempName);
        if (QFile::exists(tempPath)) return tempPath;
    }

    QDir dir(tempDirAbs);
    const QFileInfoList files = dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot, QDir::Time | QDir::Reversed);
    for (const QFileInfo& fi : files) {
        if (isSupportedImageExtension(fi.suffix().toLower())) {
            return fi.absoluteFilePath();
        }
    }
    return QString();
}

QJsonObject MainWindow::projectArgs() const {
    QJsonObject root;
    root["schemaVersion"] = 2;

    QJsonObject controls;
    controls["surfaceFinishIndex"] = combo_surfaceFinish ? combo_surfaceFinish->currentIndex() : 0;
    controls["maskColorIndex"] = combo_maskColor ? combo_maskColor->currentIndex() : 0;
    controls["goldThresh"] = s_gold ? s_gold->value() : 0;
    controls["silkThresh"] = s_silk ? s_silk->value() : 0;
    controls["transThresh"] = s_trans ? s_trans->value() : 0;
    controls["copperDepth"] = s_copperDepth ? s_copperDepth->value() : 0;
    controls["speckEnable"] = check_speckEnable ? check_speckEnable->isChecked() : false;
    controls["speckMinArea"] = s_speckArea ? s_speckArea->value() : 0;
    controls["edgeSmoothEnable"] = check_edgeSmooth && check_edgeSmooth->isChecked();
    controls["edgeSmoothRadius"] = s_edgeSmooth ? s_edgeSmooth->value() : 0;
    controls["globalMeshEnable"] = check_globalMesh ? check_globalMesh->isChecked() : false;
    controls["globalMeshShape"] = combo_globalMeshShape ? combo_globalMeshShape->currentIndex() : 0;
    controls["globalMeshArrangement"] = combo_globalMeshArrangement ? combo_globalMeshArrangement->currentIndex() : 0;
    controls["globalMeshPitch"] = s_globalMeshPitch ? s_globalMeshPitch->value() : 8;
    controls["globalMeshAngle"] = s_globalMeshAngle ? s_globalMeshAngle->value() : 0;
    controls["globalMeshJitter"] = s_globalMeshJitter ? s_globalMeshJitter->value() : 0;
    controls["globalMeshPolarity"] = combo_globalMeshPolarity ? combo_globalMeshPolarity->currentIndex() : 0;
    controls["globalMeshVariation"] = s_globalMeshVariation ? s_globalMeshVariation->value() : 0;
    controls["globalMeshGrayMin"] = s_globalMeshGrayMin ? s_globalMeshGrayMin->value() : 0;
    controls["globalMeshGrayMax"] = s_globalMeshGrayMax ? s_globalMeshGrayMax->value() : 100;

    controls["lightEnable"] = check_lightEnable ? check_lightEnable->isChecked() : false;
    controls["showLEDOverlay"] = check_showLEDOverlay ? check_showLEDOverlay->isChecked() : false;
    controls["autoSense"] = s_autoSense ? s_autoSense->value() : 0;
    controls["ledRadius"] = s_ledRad ? s_ledRad->value() : 0;
    controls["ledIntensity"] = s_ledIntensity ? s_ledIntensity->value() : 0;

    controls["bareSubstrateEnable"] = check_bareSubstrateEnable ? check_bareSubstrateEnable->isChecked() : false;
    controls["bareSubstrateGrayMode"] = radio_bareSubstrateGray ? radio_bareSubstrateGray->isChecked() : true;
    controls["bareSubstrateGrayA"] = s_bareSubstrateGrayA ? s_bareSubstrateGrayA->value() : 0;
    controls["bareSubstrateGrayB"] = s_bareSubstrateGrayB ? s_bareSubstrateGrayB->value() : 0;
    controls["bareSubstrateColorSimilarity"] = s_bareSubstrateColorSimilarity ? s_bareSubstrateColorSimilarity->value() : 0;

    controls["edgeEnable"] = check_edgeEnable ? check_edgeEnable->isChecked() : false;
    controls["edgeMode"] = (radio_edgeStroke && radio_edgeStroke->isChecked()) ? "stroke" : "enhance";
    controls["edgeThreshMin"] = s_edgeThresh ? s_edgeThresh->value() : 0;
    controls["edgeThreshMax"] = s_edgeThreshMax ? s_edgeThreshMax->value() : 0;
    controls["autoInvert"] = s_autoInvert ? s_autoInvert->value() : 0;
    controls["useMetalEdge"] = check_useMetalEdge ? check_useMetalEdge->isChecked() : false;
    controls["exposeMetalEdge"] = check_exposeMetalEdge ? check_exposeMetalEdge->isChecked() : true;

    root["controls"] = controls;

    QJsonObject experimental;
    experimental["edgePrefilterEnabled"] = m_edgePrefilterEnabled;
    experimental["edgePrefilterKernelSize"] = m_edgePrefilterKernelSize;
    experimental["edgePrefilterSigma"] = m_edgePrefilterSigma;
    experimental["dpEnabled"] = m_dpEnabled;
    experimental["dpTolerance"] = m_dpTolerance;
    experimental["dpLineWidth"] = m_dpLineWidth;
    experimental["edgeWidth"] = s_edgeWidth ? s_edgeWidth->value() : 1;
    experimental["edgeCorner"] = m_edgeCorner;
    root["experimental"] = experimental;

    QJsonArray strips;
    for (const LEDStrip& s : m_ledStrips) {
        QJsonObject o;
        o["startX"] = s.start.x();
        o["startY"] = s.start.y();
        o["endX"] = s.end.x();
        o["endY"] = s.end.y();
        o["radius"] = s.radius;
        o["r"] = s.color.red();
        o["g"] = s.color.green();
        o["b"] = s.color.blue();
        o["a"] = s.color.alpha();
        strips.append(o);
    }
    root["ledStrips"] = strips;

    if (!m_tempImagePath.isEmpty()) {
        root["imageFileName"] = QFileInfo(m_tempImagePath).fileName();
    }

    if (!m_regions.items.isEmpty()) root["regions"] = m_regions.toJson();
    return root;
}

void MainWindow::syncArgsToJson() {
    initTempWorkspace();
    QSaveFile file(m_tempArgsPath);
    if (!file.open(QIODevice::WriteOnly)) return;
    file.write(QJsonDocument(projectArgs()).toJson(QJsonDocument::Indented));
    file.commit();
}

bool MainWindow::loadArgsFromJson(const QString& argsPath) {
    QFile file(argsPath);
    if (!file.open(QIODevice::ReadOnly)) return false;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
    QVector<Regions::Region> regions;
    if (error.error != QJsonParseError::NoError || !document.isObject() ||
        !validateProjectArgs(document.object(), m_origin.size(), regions)) return false;
    applyProjectArgs(document.object(), regions);
    return true;
}

void MainWindow::applyProjectArgs(const QJsonObject& root, const QVector<Regions::Region>& regions) {
    cancelRegionGesture();
    m_sliderBefore.reset(); m_historySlider.clear();
    const QJsonObject controls = root.value("controls").toObject();
    const QJsonObject experimental = root.value("experimental").toObject();

    auto setSlider = [this](QSlider* s, int value) {
        if (!s) return;
        const int clamped = qBound(s->minimum(), value, s->maximum());
        QSignalBlocker blocker(s);
        s->setValue(clamped);
        updateSliderLabelText(s);
    };
    // setCheck intentionally emits the toggled() signal so UI detail panels update when loading projects
    auto setCheck = [](QCheckBox* c, bool checked) {
        if (!c) return;
        c->setChecked(checked);
    };
    auto setRadio = [](QRadioButton* r, bool checked) {
        if (!r) return;
        QSignalBlocker blocker(r);
        r->setChecked(checked);
    };
    auto setCombo = [](QComboBox* c, int index) {
        if (!c) return;
        int i = index;
        if (i < 0 || i >= c->count()) i = 0;
        QSignalBlocker blocker(c);
        c->setCurrentIndex(i);
    };

    m_isApplyingArgs = true;

    setCombo(combo_surfaceFinish, controls.value("surfaceFinishIndex").toInt(combo_surfaceFinish ? combo_surfaceFinish->currentIndex() : 0));
    setCombo(combo_maskColor, controls.value("maskColorIndex").toInt(combo_maskColor ? combo_maskColor->currentIndex() : 0));

    setSlider(s_gold, controls.value("goldThresh").toInt(s_gold ? s_gold->value() : 0));
    setSlider(s_silk, controls.value("silkThresh").toInt(s_silk ? s_silk->value() : 0));
    setSlider(s_trans, controls.value("transThresh").toInt(s_trans ? s_trans->value() : 0));
    setSlider(s_copperDepth, controls.value("copperDepth").toInt(s_copperDepth ? s_copperDepth->value() : 0));

    setCheck(check_lightEnable, controls.value("lightEnable").toBool(check_lightEnable ? check_lightEnable->isChecked() : false));
    setCheck(check_showLEDOverlay, controls.value("showLEDOverlay").toBool(check_showLEDOverlay ? check_showLEDOverlay->isChecked() : false));
    setSlider(s_autoSense, controls.value("autoSense").toInt(s_autoSense ? s_autoSense->value() : 0));
    setSlider(s_ledRad, controls.value("ledRadius").toInt(s_ledRad ? s_ledRad->value() : 0));
    setSlider(s_ledIntensity, controls.value("ledIntensity").toInt(s_ledIntensity ? s_ledIntensity->value() : 0));

    setCheck(check_bareSubstrateEnable, controls.value("bareSubstrateEnable").toBool(check_bareSubstrateEnable ? check_bareSubstrateEnable->isChecked() : false));
    const bool grayMode = controls.value("bareSubstrateGrayMode").toBool(radio_bareSubstrateGray ? radio_bareSubstrateGray->isChecked() : true);
    setRadio(radio_bareSubstrateGray, grayMode);
    setRadio(radio_bareSubstrateColor, !grayMode);
    setSlider(s_bareSubstrateGrayA, controls.value("bareSubstrateGrayA").toInt(s_bareSubstrateGrayA ? s_bareSubstrateGrayA->value() : 0));
    setSlider(s_bareSubstrateGrayB, controls.value("bareSubstrateGrayB").toInt(s_bareSubstrateGrayB ? s_bareSubstrateGrayB->value() : 0));
    setSlider(s_bareSubstrateColorSimilarity, controls.value("bareSubstrateColorSimilarity").toInt(s_bareSubstrateColorSimilarity ? s_bareSubstrateColorSimilarity->value() : 0));

    setCheck(check_speckEnable, controls.value("speckEnable").toBool(check_speckEnable ? check_speckEnable->isChecked() : false));
    setSlider(s_speckArea, controls.value("speckMinArea").toInt(s_speckArea ? s_speckArea->value() : 0));
    if (s_speckArea && check_speckEnable) s_speckArea->setEnabled(check_speckEnable->isChecked());
    const bool legacySmooth = !controls.contains("edgeSmoothEnable") && controls.contains("edgeSmoothRadius")
        && controls.value("edgeSmoothRadius").toInt() > 0;
    const int savedSmooth = controls.value("edgeSmoothRadius").toInt(s_edgeSmooth->value());
    setSlider(s_edgeSmooth, savedSmooth > 0 || controls.contains("edgeSmoothEnable") ? savedSmooth : 8);
    setCheck(check_edgeSmooth, controls.value("edgeSmoothEnable").toBool(legacySmooth));
    setCheck(check_globalMesh, controls.value("globalMeshEnable").toBool(check_globalMesh ? check_globalMesh->isChecked() : false));
    setSlider(s_globalMeshPitch, controls.value("globalMeshPitch").toInt(s_globalMeshPitch ? s_globalMeshPitch->value() : 8));
    setSlider(s_globalMeshAngle, controls.value("globalMeshAngle").toInt(s_globalMeshAngle ? s_globalMeshAngle->value() : 0));
    setSlider(s_globalMeshJitter, controls.value("globalMeshJitter").toInt(s_globalMeshJitter ? s_globalMeshJitter->value() : 0));
    if (combo_globalMeshPolarity) combo_globalMeshPolarity->setCurrentIndex(qBound(0, controls.value("globalMeshPolarity").toInt(0), 1));
    setSlider(s_globalMeshVariation, controls.value("globalMeshVariation").toInt(s_globalMeshVariation ? s_globalMeshVariation->value() : 0));
    setSlider(s_globalMeshGrayMin, controls.value("globalMeshGrayMin").toInt(s_globalMeshGrayMin ? s_globalMeshGrayMin->value() : 0));
    setSlider(s_globalMeshGrayMax, controls.value("globalMeshGrayMax").toInt(s_globalMeshGrayMax ? s_globalMeshGrayMax->value() : 100));
    if (combo_globalMeshShape) combo_globalMeshShape->setCurrentIndex(qBound(0, controls.value("globalMeshShape").toInt(0), 3));
    if (combo_globalMeshArrangement) combo_globalMeshArrangement->setCurrentIndex(qBound(0, controls.value("globalMeshArrangement").toInt(0), 3));

    setCheck(check_edgeEnable, legacySmooth || controls.value("edgeEnable").toBool(true));
    const QString edgeMode = controls.value("edgeMode").toString(QStringLiteral("stroke"));
    setRadio(radio_edgeStroke, edgeMode == "stroke");
    setRadio(radio_edgeEnhance, edgeMode != "stroke");
    setSlider(s_edgeThresh, controls.value("edgeThreshMin").toInt(s_edgeThresh ? s_edgeThresh->value() : 0));
    setSlider(s_edgeThreshMax, controls.value("edgeThreshMax").toInt(s_edgeThreshMax ? s_edgeThreshMax->value() : 0));
    setSlider(s_autoInvert, controls.value("autoInvert").toInt(s_autoInvert ? s_autoInvert->value() : 0));
    setCheck(check_useMetalEdge, controls.value("useMetalEdge").toBool(check_useMetalEdge ? check_useMetalEdge->isChecked() : false));
    setCheck(check_exposeMetalEdge, controls.value("exposeMetalEdge").toBool(check_exposeMetalEdge ? check_exposeMetalEdge->isChecked() : true));

    m_edgePrefilterEnabled = experimental.value("edgePrefilterEnabled").toBool(m_edgePrefilterEnabled);
    m_edgePrefilterKernelSize = experimental.value("edgePrefilterKernelSize").toInt(m_edgePrefilterKernelSize);
    m_edgePrefilterSigma = experimental.value("edgePrefilterSigma").toDouble(m_edgePrefilterSigma);
    m_dpEnabled = experimental.value("dpEnabled").toBool(m_dpEnabled);
    m_dpTolerance = experimental.value("dpTolerance").toDouble(m_dpTolerance);
    m_dpLineWidth = experimental.value("dpLineWidth").toInt(m_dpLineWidth);
    setSlider(s_edgeWidth, experimental.value("edgeWidth").toInt(s_edgeWidth ? s_edgeWidth->value() : 1));
    m_edgeCorner = qBound(0, experimental.value("edgeCorner").toInt(m_edgeCorner), 100);

    m_ledStrips.clear();
    const QJsonArray strips = root.value("ledStrips").toArray();
    for (const QJsonValue& v : strips) {
        if (!v.isObject()) continue;
        const QJsonObject o = v.toObject();
        LEDStrip s;
        s.start = QPoint(o.value("startX").toInt(), o.value("startY").toInt());
        s.end = QPoint(o.value("endX").toInt(), o.value("endY").toInt());
        s.radius = o.value("radius").toInt(s_ledRad ? s_ledRad->value() : 150);
        s.color = QColor(
            o.value("r").toInt(255),
            o.value("g").toInt(255),
            o.value("b").toInt(255),
            o.value("a").toInt(255)
        );
        m_ledStrips.append(s);
    }

    m_regions.clear(m_origin.size()); m_regions.items = regions;
    m_knownGlobals = globalRegionParameters();
    m_isApplyingArgs = false;
    refreshRegionUI(); updateProcess();
}

bool MainWindow::saveProjectToBlg(const QString& blgPath) {
    // 每个失败分支写入具体阶段，便于界面和 MCP 直接读出原因。
    auto fail = [this](const QString& stage) {
        const QString detail = QStringLiteral("工程保存失败于：%1").arg(stage);
        setProperty("projectArchiveError", detail);
        statusBar()->showMessage(detail);
        return false;
    };
    initTempWorkspace();
    syncArgsToJson();

    if (m_origin.isNull()) return fail(QStringLiteral("源图为空"));
    // 暂存目录放在本实例的工作目录下，避免依赖系统临时目录的写权限。
    const QString stagePath = QDir(m_tempDirPath).filePath(
        QStringLiteral("stage_save_") + QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (!QDir().mkpath(stagePath)) return fail(QStringLiteral("暂存目录创建失败：") + stagePath);
    auto cleanupStage = [&stagePath]() { QDir(stagePath).removeRecursively(); };
    const QString stageImagePath = QDir(stagePath).filePath("source.png");
    const QString stageArgsPath = QDir(stagePath).filePath("args.json");
    if (!m_origin.save(stageImagePath, "PNG")) { cleanupStage(); return fail(QStringLiteral("暂存源图写入失败")); }
    QJsonObject args = projectArgs(); args["imageFileName"] = "source.png";
    QSaveFile file(stageArgsPath);
    if (!file.open(QIODevice::WriteOnly)) { cleanupStage(); return fail(QStringLiteral("参数文件打开失败")); }
    if (file.write(QJsonDocument(args).toJson(QJsonDocument::Compact)) < 0 || !file.commit()) { cleanupStage(); return fail(QStringLiteral("参数文件写入失败")); }

    const QString zipTempPath = QDir(stagePath).filePath("project.zip");
    if (QFile::exists(zipTempPath)) QFile::remove(zipTempPath);

    const QString command = QString(
        "$ErrorActionPreference='Stop'; Compress-Archive -LiteralPath @(%1, %2) -DestinationPath %3 -Force")
        .arg(psSingleQuoted(stageImagePath), psSingleQuoted(stageArgsPath), psSingleQuoted(zipTempPath));

    QProcess proc;
    proc.start("powershell", QStringList() << "-NoProfile" << "-Command" << command);
    if (!proc.waitForFinished(60000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        const QString detail = QStringLiteral("工程归档失败：%1；exit=%2；%3").arg(proc.errorString()).arg(proc.exitCode()).arg(QString::fromLocal8Bit(proc.readAllStandardError()));
        setProperty("projectArchiveError", detail);
        statusBar()->showMessage(detail);
        cleanupStage();
        return false;
    }
    setProperty("projectArchiveError", QString());

    QFile zip(zipTempPath);
    if (!zip.open(QIODevice::ReadOnly)) { cleanupStage(); return fail(QStringLiteral("归档文件读取失败")); }
    const QByteArray bytes = zip.readAll();
    zip.close();
    cleanupStage();
    QSaveFile destination(blgPath);
    if (!destination.open(QIODevice::WriteOnly)) return fail(QStringLiteral("目标文件打开失败：") + blgPath);
    if (destination.write(bytes) != bytes.size()) return fail(QStringLiteral("目标文件写入失败：") + blgPath);
    if (!destination.commit()) return fail(QStringLiteral("目标文件提交失败：") + blgPath);
    setProperty("projectArchiveError", QString());
    return true;
}

bool MainWindow::importProjectFromBlg(const QString& blgPath) {
    if (blgPath.isEmpty() || !QFile::exists(blgPath)) return false;

    initTempWorkspace();

    // 解包目录同样放在本实例的工作目录下，不依赖系统临时目录。
    const QString unpackPath = QDir(m_tempDirPath).filePath(
        QStringLiteral("stage_import_") + QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (!QDir().mkpath(unpackPath)) return false;
    struct StageGuard {
        QString path;
        ~StageGuard() { if (!path.isEmpty()) QDir(path).removeRecursively(); }
    } stageGuard{unpackPath};

    const QString zipPath = QDir(unpackPath).filePath("project.zip");
    if (!QFile::copy(blgPath, zipPath)) return false;

    const QString extractRoot = QDir(unpackPath).filePath("content");
    QDir().mkpath(extractRoot);

    const QString command = QString(
        "$ErrorActionPreference='Stop'; Expand-Archive -LiteralPath %1 -DestinationPath %2 -Force")
        .arg(psSingleQuoted(zipPath), psSingleQuoted(extractRoot));

    QProcess proc;
    proc.start("powershell", QStringList() << "-NoProfile" << "-Command" << command);
    if (!proc.waitForFinished(60000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        const QString detail = QStringLiteral("工程归档失败：%1；exit=%2；%3").arg(proc.errorString()).arg(proc.exitCode()).arg(QString::fromLocal8Bit(proc.readAllStandardError()));
        setProperty("projectArchiveError", detail);
        statusBar()->showMessage(detail);
        return false;
    }
    setProperty("projectArchiveError", QString());

    QStringList extractedImages;
    QString extractedArgsPath;
    QDirIterator it(extractRoot, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString p = it.next();
        const QFileInfo fi(p);
        const QString nameLower = fi.fileName().toLower();
        if (nameLower == "args.json") {
            if (!extractedArgsPath.isEmpty()) return false;
            extractedArgsPath = p;
            continue;
        }
        if (isSupportedImageExtension(fi.suffix().toLower())) extractedImages.append(p);
    }

    if (extractedImages.isEmpty() || extractedArgsPath.isEmpty()) return false;
    QFile argsFile(extractedArgsPath);
    if (!argsFile.open(QIODevice::ReadOnly)) return false;
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(argsFile.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) return false;
    const QJsonObject root = document.object();
    QString extractedImagePath;
    if (root.contains("imageFileName")) {
        if (!root["imageFileName"].isString()) return false;
        const QString imageName = root["imageFileName"].toString();
        if (imageName.isEmpty() || imageName.contains('/') || imageName.contains('\\')) return false;
        for (const QString& path : extractedImages) {
            if (QFileInfo(path).fileName().compare(imageName, Qt::CaseInsensitive) != 0) continue;
            if (!extractedImagePath.isEmpty()) return false;
            extractedImagePath = path;
        }
    } else if (extractedImages.size() == 1) {
        extractedImagePath = extractedImages.first();
    }
    if (extractedImagePath.isEmpty()) return false;
    QImageReader reader(extractedImagePath); reader.setAutoTransform(true);
    const QSize rawSize = reader.size();
    if (qint64(rawSize.width()) * rawSize.height() >= getMaxImportPixels()) {
        if (root.contains("regions")) {
            QMessageBox::warning(this, QStringLiteral("导入失败"), QStringLiteral("含区域的工程超过像素上限，不能自动缩放。"));
            return false;
        }
        reader.setScaledSize(scaleDownToPixelLimit(rawSize, getMaxImportPixels()));
    }
    QImage loaded = reader.read().convertToFormat(QImage::Format_RGB32);
    QVector<Regions::Region> regions;
    if (loaded.isNull() || !validateProjectArgs(root, loaded.size(), regions)) return false;

    // 解码和校验完成后才准备替换，失败不删除当前临时源图。
    const QString target = QDir(m_tempDirPath).filePath("source_" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".png");
    if (!loaded.save(target, "PNG")) return false;
    QJsonObject applied = root; applied["imageFileName"] = QFileInfo(target).fileName();
    QSaveFile file(m_tempArgsPath);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(applied).toJson()) < 0 || !file.commit()) {
        QFile::remove(target); return false;
    }
    m_origin = loaded; m_cachedRenderOrigin = QImage(); m_cachedRenderOriginSourceKey = 0;
    m_tempImagePath = target; m_previewZoom = 1; m_previewPan = QPointF(); m_isPlacing = false; m_isPanningPreview = false;
    btn_export->setEnabled(true); if (action_exportLayers) action_exportLayers->setEnabled(true);
    applyProjectArgs(applied, regions);
    cleanupTempImages(target);
    m_tempImageMTimeMs = fileStampMs(QFileInfo(target)); m_tempImageSize = QFileInfo(target).size();
    return true;
}

void MainWindow::checkTempImageUpdated() {
    if (m_tempImagePath.isEmpty() || !QFile::exists(m_tempImagePath)) return;

    const QFileInfo fi(m_tempImagePath);
    const qint64 stamp = fileStampMs(fi);
    const qint64 size = fi.size();
    if (m_tempImageMTimeMs < 0 && m_tempImageSize < 0) {
        m_tempImageMTimeMs = stamp;
        m_tempImageSize = size;
        return;
    }

    if (stamp == m_tempImageMTimeMs && size == m_tempImageSize) return;

    m_tempImageMTimeMs = stamp;
    m_tempImageSize = size;

    if (m_isApplyingArgs) return;

    if (!loadImageFromPath(m_tempImagePath, true)) {
        QMessageBox::warning(this, AppLang::tr("提示", "Notice"), AppLang::tr("检测到画图图片已变更，但重新载入失败。", "Detected Paint image change, but failed to reload."));
    }
}

void MainWindow::exportLayers() {
    if (processedOrigin.isNull()) return;

    if (m_fullResolutionGeneration != m_progressiveRenderController.currentGeneration()) {
        // 用户在渐进阶段点击导出时，先同步补齐当前参数对应的原图生产层。
        updateProcess();
    }

    QString d = QFileDialog::getExistingDirectory(this, AppLang::tr("选择导出目录", "Select Export Directory"));
    if (d.isEmpty()) return;

    const QString finishType = currentSurfaceFinishKey();
    QString finishName = finishType.contains("沉金") ? "ENIG"
                       : finishType.contains("OSP") ? "OSP"
                       : "HASL";

    bool success = m_layerGenerator.exportLayersToFiles(m_layers, d, finishName, m_ledStrips);

    if (success) {
        QMessageBox::information(this, AppLang::tr("导出成功", "Export Succeeded"), AppLang::tr("图纸已导出，灯条参考图为透明底色。", "Layers exported. LED reference layer has a transparent background."));

        // 求 star 弹窗：导出成功后引导用户去 GitHub 支持
        QMessageBox starBox(this);
        starBox.setIcon(QMessageBox::Question);
        starBox.setWindowTitle(AppLang::tr("导出成功 🎉", "Export Succeeded 🎉"));
        starBox.setText(AppLang::tr(
            "图纸已成功导出！\n\n"
            "如果「PCB_lightgraph」帮到了你，\n"
            "欢迎到 GitHub 点一个 Star 支持作者 ⭐\n\n"
            "https://github.com/tomatorigid/PCB_lightgraph",
            "Layers exported successfully!\n\n"
            "If PCB_lightgraph helped you,\n"
            "please consider giving it a Star on GitHub ⭐\n\n"
            "https://github.com/tomatorigid/PCB_lightgraph"));
        QPushButton *starBtn = starBox.addButton(AppLang::tr("去 GitHub 点个 Star ⭐", "Star on GitHub ⭐"), QMessageBox::AcceptRole);
        starBox.addButton(AppLang::tr("下次再说", "Maybe Later"), QMessageBox::RejectRole);
        starBox.exec();
        if (starBox.clickedButton() == starBtn) {
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/tomatorigid/PCB_lightgraph")));
        }
    } else {
        QMessageBox::warning(this, AppLang::tr("导出失败", "Export Failed"), AppLang::tr("导出过程中发生错误，请检查目录权限。", "An error occurred during export. Please check directory permissions."));
    }
}

float MainWindow::distanceToSegment(QPoint p, QPoint v, QPoint w) {
    float l2 = std::pow(v.x()-w.x(), 2) + std::pow(v.y()-w.y(), 2);
    if (l2 == 0.0) return std::sqrt(std::pow(p.x()-v.x(), 2) + std::pow(p.y()-v.y(), 2));
    float t = std::max(0.0f, std::min(1.0f, (float)((p.x()-v.x())*(w.x()-v.x()) + (p.y()-v.y())*(w.y()-v.y())) / l2));
    QPoint proj(v.x() + t*(w.x()-v.x()), v.y() + t*(w.y()-v.y()));
    return std::sqrt(std::pow(p.x()-proj.x(), 2) + std::pow(p.y()-proj.y(), 2));
}
void MainWindow::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    if (!m_previewComposite.isNull()) {
        clampPreviewPan();
        updateCompositePreview(m_previewComposite);
    } else if (!processedOrigin.isNull()) {
        updateProcess();
    }

    // 窗口尺寸变化只重绘当前可见阶段，不触发新的图像处理。
    if (l_copper && m_previewLayers.contains("Top_Copper")) {
        updateLayerPreview(
            l_copper,
            m_previewLayers["Top_Copper"],
            m_layerPreviewStates[l_copper]);
    }
    if (l_mask && m_previewLayers.contains("Top_Mask")) {
        updateLayerPreview(
            l_mask,
            m_previewLayers["Top_Mask"],
            m_layerPreviewStates[l_mask]);
    }
    if (l_silk && m_previewLayers.contains("Top_Silk")) {
        updateLayerPreview(
            l_silk,
            m_previewLayers["Top_Silk"],
            m_layerPreviewStates[l_silk]);
    }
    if (l_bottom && m_previewLayers.contains("Bottom_Mask")) {
        updateLayerPreview(
            l_bottom,
            m_previewLayers["Bottom_Mask"],
            m_layerPreviewStates[l_bottom]);
    }
}

void MainWindow::openPaintEditor() {
    initTempWorkspace();
    // 尝试优先使用 temp 目录下与当前 m_tempImagePath 同名的文件
    QString tempImage;
    QString name = QFileInfo(m_tempImagePath).fileName();
    if (!name.isEmpty()) {
        tempImage = QDir(m_tempDirPath).filePath(name);
        if (!QFile::exists(tempImage)) tempImage.clear();
    }

    // 若未能通过文件名定位到 temp 下的文件，使用 resolveCurrentTempImagePath() 兜底（会查找 temp 目录最新图片）
    if (tempImage.isEmpty()) tempImage = resolveCurrentTempImagePath();

    if (tempImage.isEmpty() || !QFile::exists(tempImage)) {
        QString probe = QDir(m_tempDirPath).absolutePath();
        QMessageBox::warning(this, AppLang::tr("提示", "Notice"), AppLang::tr("未能在 temp 目录找到当前图片。\n尝试的路径: %1\ntemp 目录: %2", "Unable to find current image in temp directory.\nTried: %1\ntemp dir: %2").arg(QFileInfo(m_tempImagePath).absoluteFilePath()).arg(probe));
        return;
    }

    QMessageBox::information(this, AppLang::tr("提示", "Notice"), AppLang::tr("将打开画图，请在画图中按下 Ctrl+S 进行更新渲染", "MS Paint will open. Press Ctrl+S in Paint to update the render."));
    QProcess::startDetached("mspaint", QStringList() << QDir::toNativeSeparators(QFileInfo(tempImage).absoluteFilePath()));
}

void MainWindow::applyRenderBackend(int index) {
    m_renderBackendIndex = qBound(0, index, 2);
    {
        // 显式 sync：后端选择是用户偏好，必须在切 K 进程/异常退出后依然保留。
        QSettings persist;
        persist.setValue(QStringLiteral("render/backend"), m_renderBackendIndex);
        persist.sync();
        qInfo() << "render/backend" << m_renderBackendIndex << "->" << persist.fileName()
                << persist.status();
    }
    ImageProcessor::setRenderBackend(m_renderBackendIndex == 1 ? ImageProcessor::RenderBackend::Cpu
        : (m_renderBackendIndex == 2 ? ImageProcessor::RenderBackend::Gpu
                                     : ImageProcessor::RenderBackend::Auto));
    for (int i = 0; i < m_renderBackendActions.size(); ++i) {
        if (m_renderBackendActions[i]) m_renderBackendActions[i]->setChecked(i == m_renderBackendIndex);
    }
    if (!m_origin.isNull() && !m_isApplyingArgs) updateProcess();
}
