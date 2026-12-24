#include "mainwindow.h"
#include "appinfo.h"
#include "pcb3dpreviewwidget.h"
#include "backlightcircuit.h"
#include "backlightsimdialog.h"
#include "tutorialguide.h"
#include "jlcedacli.h"
#include "boardimportdialog.h"
#include "regionslider.h"
#include "progressiverenderutils.h"
#include "speckfilter.h"
#include "edgesmoother.h"
#include "gpurenderbackend.h"
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX   // 否则 windows.h 的 min/max 宏会和 std::min/std::max 打架
#endif
#include <windows.h>
#endif
#include <tuple>
#include <algorithm>
#include <functional>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QStackedWidget>
#include <QLineEdit>
#include <QFrame>
#include <QFileDialog>
#include <QMessageBox>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QMimeData>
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
#include <QTabWidget>
#include <QSlider>
#include <QProgressBar>
#include <QLabel>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QKeyEvent>
#include <QShowEvent>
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
#include <QClipboard>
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
enum class DropFileKind {
    Invalid,
    Image,
    Project
};

static DropFileKind classifyDroppedMime(const QMimeData* mime, QString& outPath) {
    outPath.clear();
    if (!mime || !mime->hasUrls()) return DropFileKind::Invalid;
    const QList<QUrl> urls = mime->urls();
    if (urls.size() != 1) return DropFileKind::Invalid;
    const QUrl& url = urls.first();
    if (!url.isLocalFile()) return DropFileKind::Invalid;
    const QString localPath = url.toLocalFile();
    const QFileInfo fi(localPath);
    if (!fi.exists() || !fi.isFile() || fi.size() <= 0) return DropFileKind::Invalid;
    if (fi.suffix().compare(QStringLiteral("pcblg"), Qt::CaseInsensitive) == 0) {
        outPath = fi.absoluteFilePath();
        return DropFileKind::Project;
    }
    if (!QImageReader::imageFormat(localPath).isEmpty()) {
        QImageReader reader(localPath);
        if (reader.canRead()) {
            outPath = fi.absoluteFilePath();
            return DropFileKind::Image;
        }
    }
    return DropFileKind::Invalid;
}

class NoWheelEventFilter final : public QObject {
public:
    explicit NoWheelEventFilter(QObject *parent = nullptr) : QObject(parent) {}
protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() == QEvent::Wheel) {
            // 阻止滑杆/下拉框拦截滚轮事件，让滚轮统一透传给外层参数面板 QScrollArea 上下滚动
            event->ignore();
            return true;
        }
        return QObject::eventFilter(watched, event);
    }
};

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

static qint64 fileStampMs(const QFileInfo& fi) {
    return fi.exists() ? fi.lastModified().toMSecsSinceEpoch() : -1;
}

// 删除临时图片前先清除只读属性：从只读源文件（如网络盘/只读压缩包解出的图片）
// QFile::copy 得到的副本会继承只读属性，Windows 上 QFile::remove 会静默失败，
// 导致旧 source.<ext> 残留、再次导入同格式图片时 QFile::copy 因目标已存在而失败。
static bool removeFileForcing(const QString& path) {
    QFile f(path);
    if (!f.exists()) return true;
    if (!(f.permissions() & QFileDevice::WriteOwner)) {
        f.setPermissions(f.permissions() | QFileDevice::WriteOwner | QFileDevice::WriteUser);
    }
    return f.remove();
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
    setupTutorial();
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

    setWindowTitle(AppInfo::windowTitle());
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

    // 加载 3D 灯光与各层反射率设置（QSettings 持久化）
    if (m_pcb3dWidget) {
        Pcb3DPreviewWidget::LightingSettings ls;
        ls.keyIntensityPct     = s.value(QStringLiteral("light3d/keyIntensity"), ls.keyIntensityPct).toInt();
        ls.fillIntensityPct    = s.value(QStringLiteral("light3d/fillIntensity"), ls.fillIntensityPct).toInt();
        ls.rimIntensityPct     = s.value(QStringLiteral("light3d/rimIntensity"), ls.rimIntensityPct).toInt();
        ls.lightAzimuthDeg     = s.value(QStringLiteral("light3d/azimuth"), ls.lightAzimuthDeg).toInt();
        ls.lightElevationDeg   = s.value(QStringLiteral("light3d/elevation"), ls.lightElevationDeg).toInt();
        ls.colorTempK          = s.value(QStringLiteral("light3d/colorTempK"), ls.colorTempK).toInt();
        ls.ambientIntensityPct = s.value(QStringLiteral("light3d/ambientIntensity"), ls.ambientIntensityPct).toInt();
        ls.envIntensityPct     = s.value(QStringLiteral("light3d/envIntensity"), ls.envIntensityPct).toInt();
        ls.envRotationDeg      = s.value(QStringLiteral("light3d/envRotation"), ls.envRotationDeg).toInt();
        ls.ambientTempK        = s.value(QStringLiteral("light3d/ambientTempK"), ls.ambientTempK).toInt();
        ls.metalReflectPct     = s.value(QStringLiteral("light3d/metalReflect"), ls.metalReflectPct).toInt();
        ls.metalGlossPct       = s.value(QStringLiteral("light3d/metalGloss"), ls.metalGlossPct).toInt();
        ls.maskReflectPct      = s.value(QStringLiteral("light3d/maskReflect"), ls.maskReflectPct).toInt();
        ls.maskGlossPct        = s.value(QStringLiteral("light3d/maskGloss"), ls.maskGlossPct).toInt();
        ls.silkReflectPct      = s.value(QStringLiteral("light3d/silkReflect"), ls.silkReflectPct).toInt();
        ls.silkGlossPct        = s.value(QStringLiteral("light3d/silkGloss"), ls.silkGlossPct).toInt();
        ls.bareReflectPct      = s.value(QStringLiteral("light3d/bareReflect"), ls.bareReflectPct).toInt();
        ls.bareGlossPct        = s.value(QStringLiteral("light3d/bareGloss"), ls.bareGlossPct).toInt();
        ls.ledBacklightGainPct = s.value(QStringLiteral("light3d/ledBacklightGain"), ls.ledBacklightGainPct).toInt();
        ls.autoDimOnLed        = s.value(QStringLiteral("light3d/autoDimOnLed"), ls.autoDimOnLed).toBool();
        ls.autoDimLevelPct     = s.value(QStringLiteral("light3d/autoDimLevel"), ls.autoDimLevelPct).toInt();
        ls.exposurePct         = s.value(QStringLiteral("light3d/exposure"), ls.exposurePct).toInt();
        ls.reliefStrengthPct   = s.value(QStringLiteral("light3d/reliefStrength"), ls.reliefStrengthPct).toInt();
        ls.bgBrightnessPct     = s.value(QStringLiteral("light3d/bgBrightness"), ls.bgBrightnessPct).toInt();
        m_pcb3dWidget->setLightingSettings(ls);
        connect(m_pcb3dWidget, &Pcb3DPreviewWidget::lightingSettingsChanged, this, [this]() {
            if (!m_pcb3dWidget) return;
            const auto cur = m_pcb3dWidget->lightingSettings();
            QSettings st;
            st.setValue(QStringLiteral("light3d/azimuth"), cur.lightAzimuthDeg);
            st.setValue(QStringLiteral("light3d/elevation"), cur.lightElevationDeg);
        });
    }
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

    // --- 左侧：动态效果预览 (支持 2D 正/背面 与 3D 金属光泽预览) ---
    QVBoxLayout *leftLayout = new QVBoxLayout;

    // 预览模式与正/背面切换工具栏
    m_previewToolbarWidget = new QWidget;
    QHBoxLayout *previewToolbar = new QHBoxLayout(m_previewToolbarWidget);
    previewToolbar->setContentsMargins(0, 0, 0, 2);
    previewToolbar->setSpacing(6);

    QButtonGroup *previewModeGroup = new QButtonGroup(central);
    previewModeGroup->setExclusive(true);
    m_btnPreview2D = new QPushButton;
    m_btnPreview2D->setCheckable(true);
    m_btnPreview2D->setChecked(true);
    m_btnPreview2D->setMinimumHeight(28);
    m_btnPreview3D = new QPushButton;
    m_btnPreview3D->setCheckable(true);
    m_btnPreview3D->setMinimumHeight(28);
    previewModeGroup->addButton(m_btnPreview2D, 0);
    previewModeGroup->addButton(m_btnPreview3D, 1);

    QFrame *toolbarSep = new QFrame;
    toolbarSep->setFrameShape(QFrame::VLine);
    toolbarSep->setFrameShadow(QFrame::Sunken);

    QButtonGroup *previewSideGroup = new QButtonGroup(central);
    previewSideGroup->setExclusive(true);
    m_btnSideFront = new QPushButton;
    m_btnSideFront->setCheckable(true);
    m_btnSideFront->setChecked(true);
    m_btnSideFront->setMinimumHeight(28);
    m_btnSideBack = new QPushButton;
    m_btnSideBack->setCheckable(true);
    m_btnSideBack->setMinimumHeight(28);
    previewSideGroup->addButton(m_btnSideFront, 0);
    previewSideGroup->addButton(m_btnSideBack, 1);

    m_btn3DReset = new QPushButton;
    m_btn3DReset->setMinimumHeight(28);
    m_btn3DReset->setVisible(false);

    m_btn3DLighting = new QPushButton;
    m_btn3DLighting->setMinimumHeight(28);
    m_btn3DLighting->setVisible(false);

    m_activeSideBadgeLabel = new QLabel;
    m_activeSideBadgeLabel->setStyleSheet("QLabel { color: #9ecbff; font-weight: 600; padding: 2px 6px; }");

    previewToolbar->addWidget(m_btnPreview2D);
    previewToolbar->addWidget(m_btnPreview3D);
    previewToolbar->addWidget(toolbarSep);
    previewToolbar->addWidget(m_btnSideFront);
    previewToolbar->addWidget(m_btnSideBack);
    previewToolbar->addWidget(m_btn3DReset);
    previewToolbar->addWidget(m_btn3DLighting);
    previewToolbar->addStretch();
    previewToolbar->addWidget(m_activeSideBadgeLabel);

    connect(m_btnPreview2D, &QPushButton::clicked, this, [this]() { setPreviewMode(PreviewMode::Mode2D); });
    connect(m_btnPreview3D, &QPushButton::clicked, this, [this]() { setPreviewMode(PreviewMode::Mode3D); });
    connect(m_btnSideFront, &QPushButton::clicked, this, [this]() { setPreviewSide(BoardSide::Front); });
    connect(m_btnSideBack, &QPushButton::clicked, this, [this]() { setPreviewSide(BoardSide::Back); });
    connect(m_btn3DReset, &QPushButton::clicked, this, [this]() {
        if (m_pcb3dWidget) m_pcb3dWidget->resetCamera(true);
    });
    connect(m_btn3DLighting, &QPushButton::clicked, this, &MainWindow::open3DLightingSettingsDialog);

    l_composite = new QLabel("请导入图片...");
    l_composite->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    l_composite->setMinimumSize(400, 400); // 设置保底尺寸
    l_composite->setAlignment(Qt::AlignCenter); // 关键：居中显示，方便计算偏移
    // Fluent 深色卡片样式（内联 QSS 会覆盖 QStyle 绘制，仅对纯容器控件使用）
    l_composite->setStyleSheet("QLabel { background-color: #232323; border-radius: 10px; }");
    l_composite->setAcceptDrops(true);
    l_composite->installEventFilter(this);

    m_pcb3dWidget = new Pcb3DPreviewWidget;
    m_pcb3dWidget->setAcceptDrops(true);
    m_pcb3dWidget->installEventFilter(this);

    // 无图片时的预览区占位页：将原先的纯文字提示升级为醒目的居中“导入图片”按钮
    m_emptyPreviewPage = new QFrame;
    m_emptyPreviewPage->setObjectName(QStringLiteral("previewEmptyPage"));
    m_emptyPreviewPage->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_emptyPreviewPage->setMinimumSize(400, 400);
    m_emptyPreviewPage->setAcceptDrops(true);
    m_emptyPreviewPage->installEventFilter(this);
    m_emptyPreviewPage->setStyleSheet(QStringLiteral(
        "QFrame#previewEmptyPage { background-color: #232323; border-radius: 10px; }"));
    auto *emptyOuterLay = new QVBoxLayout(m_emptyPreviewPage);
    emptyOuterLay->setContentsMargins(24, 24, 24, 24);
    emptyOuterLay->addStretch();

    auto *emptyCard = new QFrame(m_emptyPreviewPage);
    emptyCard->setObjectName(QStringLiteral("previewEmptyCard"));
    emptyCard->setMinimumWidth(380);
    emptyCard->setMaximumWidth(520);
    emptyCard->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    emptyCard->setStyleSheet(QStringLiteral(
        "QFrame#previewEmptyCard {"
        "  background-color: #2A2A2A;"
        "  border: 1px dashed #4A4A4A;"
        "  border-radius: 10px;"
        "}"));
    auto *emptyCardLay = new QVBoxLayout(emptyCard);
    emptyCardLay->setContentsMargins(28, 26, 28, 26);
    emptyCardLay->setSpacing(14);

    m_btnEmptyImport = new QPushButton(emptyCard);
    m_btnEmptyImport->setObjectName(QStringLiteral("previewEmptyImportBtn"));
    m_btnEmptyImport->setProperty("accent", true);
    m_btnEmptyImport->setCursor(Qt::PointingHandCursor);
    m_btnEmptyImport->setMinimumSize(184, 42);
    connect(m_btnEmptyImport, &QPushButton::clicked, this, &MainWindow::loadAndProcess);
    emptyCardLay->addWidget(m_btnEmptyImport, 0, Qt::AlignHCenter);

    m_emptyImportHintLabel = new QLabel(emptyCard);
    m_emptyImportHintLabel->setAlignment(Qt::AlignCenter);
    m_emptyImportHintLabel->setWordWrap(true);
    m_emptyImportHintLabel->setMinimumWidth(320);
    m_emptyImportHintLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::MinimumExpanding);
    m_emptyImportHintLabel->setStyleSheet(QStringLiteral(
        "QLabel { color: #9E9E9E; font-size: 12px; padding: 2px 4px; background: transparent; border: none; }"));
    emptyCardLay->addWidget(m_emptyImportHintLabel);

    emptyOuterLay->addWidget(emptyCard, 0, Qt::AlignCenter);
    emptyOuterLay->addStretch();

    m_previewStack = new QStackedWidget;
    m_previewStack->setObjectName(QStringLiteral("previewStack"));
    m_previewStack->setAcceptDrops(true);
    m_previewStack->installEventFilter(this);
    m_previewStack->addWidget(l_composite);        // index 0: 2D
    m_previewStack->addWidget(m_pcb3dWidget);      // index 1: 3D
    m_previewStack->addWidget(m_emptyPreviewPage); // index 2: 无图片导入按钮占位
    m_previewStack->setCurrentWidget(m_emptyPreviewPage);

    m_previewHintLabel = new QLabel;
    leftLayout->addWidget(m_previewToolbarWidget);
    leftLayout->addWidget(m_previewHintLabel);
    leftLayout->addWidget(m_previewStack, 5); // 权重分配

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

    // 艺术画类型（透光艺术画 / 双面艺术画）与丝印工艺（普通丝印 / 彩色丝印）
    m_artModeLabel = new QLabel;
    combo_artMode = new QComboBox();
    combo_artMode->addItem(QStringLiteral("透光艺术画"), QStringLiteral("backlit"));
    combo_artMode->addItem(QStringLiteral("双面艺术画"), QStringLiteral("double_sided"));
    connect(combo_artMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (m_isApplyingArgs) return;
        setArtMode(idx == 1 ? ArtMode::DoubleSided : ArtMode::Backlit, true);
    });
    m_btnReplaceBackImage = new QPushButton;
    m_btnReplaceBackImage->setVisible(false);
    connect(m_btnReplaceBackImage, &QPushButton::clicked, this, [this]() {
        openBoardCropDialog(/*forceDoubleSided=*/true, /*initialActiveSide=*/1, /*preserveBackControls=*/true);
    });
    basicContentLayout->addWidget(m_artModeLabel);
    basicContentLayout->addWidget(combo_artMode);
    basicContentLayout->addWidget(m_btnReplaceBackImage);

    m_silkModeLabel = new QLabel;
    combo_silkMode = new QComboBox();
    combo_silkMode->addItem(QStringLiteral("普通丝印"), QStringLiteral("normal"));
    combo_silkMode->addItem(QStringLiteral("彩色丝印"), QStringLiteral("color"));
    connect(combo_silkMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (m_isApplyingArgs) return;
        setSilkMode(idx == 1 ? SilkMode::Color : SilkMode::Normal);
    });
    basicContentLayout->addWidget(m_silkModeLabel);
    basicContentLayout->addWidget(combo_silkMode);

    combo_surfaceFinish = new QComboBox();
    combo_surfaceFinish->addItem(QStringLiteral("沉金 (金黄色)"), QStringLiteral("沉金 (金黄色)"));
    combo_surfaceFinish->addItem(QStringLiteral("喷锡 (银色)"), QStringLiteral("喷锡 (银色)"));
    combo_surfaceFinish->addItem(QStringLiteral("OSP (玫瑰金)"), QStringLiteral("OSP (玫瑰金)"));
    // 当表面处理变更时，除了更新处理外，还要确保边缘面板的金属勾线状态被正确同步
    connect(combo_surfaceFinish, QOverload<int>::of(&QComboBox::currentIndexChanged), [=](int){
        if (m_isApplyingArgs) return;
        if (isColorSilkMode() && combo_surfaceFinish->currentIndex() != 0) {
            QSignalBlocker b(combo_surfaceFinish);
            combo_surfaceFinish->setCurrentIndex(0);
            return;
        }
        if (!isColorSilkMode()) m_savedNormalFinishIndex = combo_surfaceFinish->currentIndex();
        if (check_useMetalEdge && s_autoInvert) s_autoInvert->setEnabled(!isColorSilkMode() && !check_useMetalEdge->isChecked());
        renderBothSidesIfSharedChanged();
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
    connect(combo_maskColor, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_isApplyingArgs) return;
        renderBothSidesIfSharedChanged();
    });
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

    // 细碎描边的面积阈值：独立可折叠开关栏目（展开 = 启用，收起 = 关闭）
    QGroupBox *group_edgeSpeck = new QGroupBox;
    m_groupEdgeSpeck = group_edgeSpeck;
    QVBoxLayout *edgeSpeckGroupLayout = new QVBoxLayout(group_edgeSpeck);
    edgeSpeckGroupLayout->setContentsMargins(9, 4, 9, 9);
    check_edgeSpeckEnable = new QCheckBox(group_edgeSpeck);
    check_edgeSpeckEnable->setObjectName(QStringLiteral("edgeSpeckEnable"));
    check_edgeSpeckEnable->hide(); // 功能开关已并入分组展开状态：展开=启用，收起=关闭
    QWidget *edgeSpeckDetailWidget = new QWidget(group_edgeSpeck);
    QVBoxLayout *edgeSpeckDetailLayout = new QVBoxLayout(edgeSpeckDetailWidget);
    edgeSpeckDetailLayout->setContentsMargins(0, 0, 0, 0);
    s_edgeSpeckArea = createSlider(QStringLiteral("细碎描边面积 (像素)"), 0, 500, 0, edgeSpeckDetailLayout);
    edgeSpeckGroupLayout->addWidget(edgeSpeckDetailWidget);
    ctrl->addWidget(group_edgeSpeck);
    m_collapsibleGroups.insert(group_edgeSpeck, edgeSpeckDetailWidget);
    m_groupToggleCheckbox.insert(group_edgeSpeck, check_edgeSpeckEnable);
    group_edgeSpeck->installEventFilter(this);
    edgeSpeckDetailWidget->setMaximumHeight(0);
    edgeSpeckDetailWidget->hide();
    connect(check_edgeSpeckEnable, &QCheckBox::toggled, this, [this, edgeSpeckDetailWidget](bool enabled) {
        toggleContent(edgeSpeckDetailWidget, enabled);
        if (s_edgeSpeckArea) s_edgeSpeckArea->setEnabled(enabled);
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

    // 板框外形设置：圆角与钥匙链孔（全板共享，正反面贯通对齐；折叠时不关闭已生效参数）
    m_groupBoardShape = new QGroupBox;
    QVBoxLayout *boardShapeOuter = new QVBoxLayout(m_groupBoardShape);
    QWidget *boardShapeContent = new QWidget(m_groupBoardShape);
    QVBoxLayout *boardShapeLayout = new QVBoxLayout(boardShapeContent);
    boardShapeLayout->setContentsMargins(0, 0, 0, 0);

    auto invalidateOtherSideForBoardShape = [this]() {
        if (isDoubleSidedMode() && !m_sides[1 - activeSideIndex()].origin.isNull()) {
            const int otherIdx = 1 - activeSideIndex();
            m_sides[otherIdx].rawCopper = QImage();
            m_sides[otherIdx].previewComposite = QImage();
            m_sides[otherIdx].previewComposite3D = QImage();
            m_sides[otherIdx].exportLayers.clear();
        }
    };

    auto createBoardShapeSlider = [this, invalidateOtherSideForBoardShape](
        const QString& title, int min, int max, int def, QVBoxLayout* layout, bool isPosSlider) -> QSlider*
    {
        QLabel *lbl = new QLabel(QString("%1: %2").arg(title).arg(def));
        lbl->setWordWrap(true);
        QSlider *s = new QSlider(Qt::Horizontal);
        s->setProperty("valueLabel", QVariant::fromValue(lbl));
        s->setProperty("titleZh", title);
        s->setRange(min, max);
        s->setValue(def);
        bindSliderLabelEdit(lbl, s);
        m_registeredSliders.append(s);
        layout->addWidget(lbl);
        layout->addWidget(s);

        connect(s, &QSlider::valueChanged, this, [this, s, isPosSlider, invalidateOtherSideForBoardShape](int) {
            updateSliderLabelText(s);
            if (m_isApplyingArgs) return;
            if (isPosSlider) {
                if (combo_holePreset && combo_holePreset->currentIndex() != BoardShapeConfig::Custom) {
                    QSignalBlocker b(combo_holePreset);
                    combo_holePreset->setCurrentIndex(BoardShapeConfig::Custom);
                }
            } else {
                updateSlotLengthRange();
                if (combo_holePreset && combo_holePreset->currentIndex() != BoardShapeConfig::Custom) {
                    updateBoardShapePresetCoords();
                }
            }
            invalidateOtherSideForBoardShape();
            if (m_origin.isNull()) {
                updateProcess();
            } else if (s->isSliderDown()) {
                m_progressiveRenderController.sliderValueChanged(m_origin.size());
            } else {
                renderBothSidesIfSharedChanged();
            }
        });
        connect(s, &QSlider::sliderPressed, this, [this]() {
            if (!m_origin.isNull()) m_progressiveRenderController.sliderPressed(m_origin.size());
        });
        connect(s, &QSlider::sliderReleased, this, [this, invalidateOtherSideForBoardShape]() {
            if (!m_origin.isNull()) {
                invalidateOtherSideForBoardShape();
                if (isDoubleSidedMode() && m_previewMode == PreviewMode::Mode3D) {
                    renderInactiveSideIfNeeded();
                }
                m_progressiveRenderController.sliderReleased(m_origin.size());
            }
        });
        return s;
    };

    m_btnEditCrop = new QPushButton;
    m_btnEditCrop->setEnabled(false);
    connect(m_btnEditCrop, &QPushButton::clicked, this, [this]() {
        openBoardCropDialog(/*forceDoubleSided=*/false, activeSideIndex(), /*preserveBackControls=*/true);
    });
    boardShapeLayout->addWidget(m_btnEditCrop);

    s_cornerRadius = createBoardShapeSlider(QStringLiteral("板框圆角半径 (%)"), 0, 50, 0, boardShapeLayout, false);

    check_holeEnable = new QCheckBox;
    check_holeEnable->setChecked(false);
    boardShapeLayout->addWidget(check_holeEnable);

    m_holeDetailWidget = new QWidget(boardShapeContent);
    QVBoxLayout *holeLayout = new QVBoxLayout(m_holeDetailWidget);
    holeLayout->setContentsMargins(0, 4, 0, 0);

    m_holeShapeLabel = new QLabel;
    combo_holeShape = new QComboBox;
    combo_holeShape->addItems({
        QStringLiteral("圆形挂孔"),
        QStringLiteral("长条圆角开槽（穿挂绳/条带）")
    });
    holeLayout->addWidget(m_holeShapeLabel);
    holeLayout->addWidget(combo_holeShape);

    m_holePresetLabel = new QLabel;
    combo_holePreset = new QComboBox;
    combo_holePreset->addItems({
        QStringLiteral("顶部居中"), QStringLiteral("左上角"), QStringLiteral("右上角"),
        QStringLiteral("左侧居中"), QStringLiteral("右侧居中"),
        QStringLiteral("底部居中"), QStringLiteral("左下角"), QStringLiteral("右下角"),
        QStringLiteral("自定义")
    });
    holeLayout->addWidget(m_holePresetLabel);
    holeLayout->addWidget(combo_holePreset);

    check_holeExternalTab = new QCheckBox;
    check_holeExternalTab->setChecked(false);
    holeLayout->addWidget(check_holeExternalTab);

    s_holePosX = createBoardShapeSlider(QStringLiteral("孔位 X (%)"), 0, 100, 50, holeLayout, true);
    s_holePosY = createBoardShapeSlider(QStringLiteral("孔位 Y (%)"), 0, 100, 10, holeLayout, true);
    s_holeDiameter = createBoardShapeSlider(QStringLiteral("孔径 (% 短边)"), 2, 25, 6, holeLayout, false);
    s_holeSlotLength = createBoardShapeSlider(QStringLiteral("开槽长度 (% 短边)"), 6, 45, 18, holeLayout, false);

    check_holeMetalRing = new QCheckBox;
    check_holeMetalRing->setChecked(true);
    holeLayout->addWidget(check_holeMetalRing);

    s_holeRingWidth = createBoardShapeSlider(QStringLiteral("金属包边环宽 (%)"), 1, 10, 2, holeLayout, false);

    boardShapeLayout->addWidget(m_holeDetailWidget);
    boardShapeOuter->addWidget(boardShapeContent);
    ctrl->addWidget(m_groupBoardShape);
    m_collapsibleGroups.insert(m_groupBoardShape, boardShapeContent);
    m_groupBoardShape->installEventFilter(this);
    boardShapeContent->setMaximumHeight(0);
    boardShapeContent->hide();

    connect(check_holeEnable, &QCheckBox::toggled, this, [this, invalidateOtherSideForBoardShape](bool on) {
        updateBoardShapeControlState();
        if (m_isApplyingArgs) return;
        if (on && combo_holePreset && combo_holePreset->currentIndex() != BoardShapeConfig::Custom) {
            updateBoardShapePresetCoords();
        }
        invalidateOtherSideForBoardShape();
        renderBothSidesIfSharedChanged();
    });
    connect(combo_holeShape, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, invalidateOtherSideForBoardShape](int) {
        updateBoardShapeControlState();
        if (m_isApplyingArgs) return;
        if (combo_holePreset && combo_holePreset->currentIndex() != BoardShapeConfig::Custom) {
            updateBoardShapePresetCoords();
        }
        invalidateOtherSideForBoardShape();
        renderBothSidesIfSharedChanged();
    });
    connect(combo_holePreset, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, invalidateOtherSideForBoardShape](int idx) {
        if (m_isApplyingArgs) return;
        if (idx != BoardShapeConfig::Custom) {
            updateBoardShapePresetCoords();
        }
        invalidateOtherSideForBoardShape();
        renderBothSidesIfSharedChanged();
    });
    connect(check_holeExternalTab, &QCheckBox::toggled, this, [this, invalidateOtherSideForBoardShape](bool) {
        updateBoardShapeControlState();
        if (m_isApplyingArgs) return;
        if (combo_holePreset && combo_holePreset->currentIndex() != BoardShapeConfig::Custom) {
            updateBoardShapePresetCoords();
        }
        invalidateOtherSideForBoardShape();
        renderBothSidesIfSharedChanged();
    });
    connect(check_holeMetalRing, &QCheckBox::toggled, this, [this, invalidateOtherSideForBoardShape](bool) {
        updateBoardShapeControlState();
        if (m_isApplyingArgs) return;
        if (combo_holePreset && combo_holePreset->currentIndex() != BoardShapeConfig::Custom) {
            updateBoardShapePresetCoords();
        }
        invalidateOtherSideForBoardShape();
        renderBothSidesIfSharedChanged();
    });
    updateBoardShapeControlState();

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
    check_showLEDOverlay->setChecked(true);
    connect(check_showLEDOverlay, &QCheckBox::toggled, [=](bool){ updateProcess(); });
    lightDetailLayout->addWidget(check_showLEDOverlay);

    // 传统自由灯条自动布灯区（开启「背光电路板与结构」后自动隐藏，由下方硬件规格区统一接管，避免两个布灯入口冲突）
    m_lightLegacyAutoRow = new QWidget(lightDetailWidget);
    QVBoxLayout *legacyAutoLay = new QVBoxLayout(m_lightLegacyAutoRow);
    legacyAutoLay->setContentsMargins(0, 0, 0, 0);
    legacyAutoLay->setSpacing(4);
    // LED-F7：这个滑块的实际语义是「自动布多少根灯条」（值直接作为 targetCount 传给
    // autoSuggestLEDs，0 表示清空、不布灯），不是"敏感度"。原文案会让人以为在调灵敏度。
    s_autoSense = createSlider("自动布灯数量(0不开)", 0, 10, 3, legacyAutoLay);
    m_btnAutoLed = new QPushButton;
    connect(m_btnAutoLed, &QPushButton::clicked, this, &MainWindow::autoSuggestLEDs);
    legacyAutoLay->addWidget(m_btnAutoLed);
    lightDetailLayout->addWidget(m_lightLegacyAutoRow);

    m_lightManagedHintLabel = new QLabel(lightDetailWidget);
    m_lightManagedHintLabel->setWordWrap(true);
    m_lightManagedHintLabel->setStyleSheet(QStringLiteral(
        "QLabel { color: #A8A8A8; background-color: #232323; border: 1px solid #3D3D3D; border-radius: 6px; padding: 5px 8px; font-size: 11px; }"));
    m_lightManagedHintLabel->hide();
    lightDetailLayout->addWidget(m_lightManagedHintLabel);

    s_ledRad = createSlider("灯光散射半径", 20, 500, 150, lightDetailLayout);
    s_ledIntensity = createSlider("灯光中心不透明度", 0, 255, 200, lightDetailLayout);
    // LED-F6：渲染始终使用全局滑块值（乘预览比例），而每条灯条的 radius 只是创建时的快照，
    // 滑块后续变化不会同步，工程里保存的半径就与实际渲染值脱节。这里把 radius 同步为滑块值，
    // 让“存下来的半径”与“真正用于渲染的半径”一致；渲染路径本身不变。
    connect(s_ledRad, &QSlider::valueChanged, this, [this](int v) {
        for (LEDStrip& strip : m_ledStrips) strip.radius = v;
    });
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

    // 背光电路板与铜柱结构（阶段 1：光源规格 + 铜柱 + 3D 双板叠装仿真 + 全硬件选型）
    QGroupBox *group_blAssembly = new QGroupBox;
    m_groupBacklightAssembly = group_blAssembly;
    QVBoxLayout *blGroupLayout = new QVBoxLayout(group_blAssembly);
    check_blAssemblyEnable = new QCheckBox(group_blAssembly);
    check_blAssemblyEnable->setChecked(false);
    check_blAssemblyEnable->hide(); // 展开 = 启用，收起 = 关闭

    QWidget *blDetailWidget = new QWidget(group_blAssembly);
    QVBoxLayout *blLay = new QVBoxLayout(blDetailWidget);
    blLay->setContentsMargins(0, 0, 0, 0);
    blLay->setSpacing(6);

    auto onBlConfigChanged = [this](bool syncRadius) {
        if (m_isApplyingArgs) return;
        updateBacklightAssemblyControlState();
        if (syncRadius && check_blAssemblyEnable && check_blAssemblyEnable->isChecked()
            && check_blLinkRadius && check_blLinkRadius->isChecked()
            && s_ledRad && !m_origin.isNull()) {
            const int physRad = BacklightAssembly::computePhysicalLightRadiusPx(
                currentBacklightAssembly(), currentBoardShape(), m_origin.size());
            QSignalBlocker b(s_ledRad);
            s_ledRad->setValue(qBound(s_ledRad->minimum(), physRad, s_ledRad->maximum()));
            updateSliderLabelText(s_ledRad);
            for (LEDStrip& strip : m_ledStrips) strip.radius = s_ledRad->value();
        }
        refreshBacklightElectricalSummary();
        updateProcess();
    };

    check_blShow3DDriver = new QCheckBox(blDetailWidget);
    check_blShow3DDriver->setChecked(true);
    connect(check_blShow3DDriver, &QCheckBox::toggled, this, [onBlConfigChanged](bool) { onBlConfigChanged(false); });
    blLay->addWidget(check_blShow3DDriver);

    check_blLinkRadius = new QCheckBox(blDetailWidget);
    check_blLinkRadius->setChecked(true);
    connect(check_blLinkRadius, &QCheckBox::toggled, this, [onBlConfigChanged](bool on) { onBlConfigChanged(on); });
    blLay->addWidget(check_blLinkRadius);

    m_blStandoffSpecLabel = new QLabel(blDetailWidget);
    combo_blStandoffSpec = new QComboBox(blDetailWidget);
    combo_blStandoffSpec->addItems({"M2", "M1.6"});
    connect(combo_blStandoffSpec, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [onBlConfigChanged](int) { onBlConfigChanged(false); });
    blLay->addWidget(m_blStandoffSpecLabel);
    blLay->addWidget(combo_blStandoffSpec);

    m_blStandoffCountLabel = new QLabel(blDetailWidget);
    combo_blStandoffCount = new QComboBox(blDetailWidget);
    combo_blStandoffCount->addItems({"4", "2"});
    connect(combo_blStandoffCount, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [onBlConfigChanged](int) { onBlConfigChanged(false); });
    blLay->addWidget(m_blStandoffCountLabel);
    blLay->addWidget(combo_blStandoffCount);

    s_blStandoffHeight = createSlider(QStringLiteral("铜柱高度 (mm)"), 2, 10, 4, blLay);
    connect(s_blStandoffHeight, &QSlider::valueChanged, this, [onBlConfigChanged](int) { onBlConfigChanged(true); });

    m_blDriverMaskLabel = new QLabel(blDetailWidget);
    combo_blDriverMaskColor = new QComboBox(blDetailWidget);
    combo_blDriverMaskColor->addItems({"0", "1", "2", "3", "4", "5", "6"});
    combo_blDriverMaskColor->setCurrentIndex(4); // 默认白色高反光
    connect(combo_blDriverMaskColor, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [onBlConfigChanged](int) { onBlConfigChanged(false); });
    blLay->addWidget(m_blDriverMaskLabel);
    blLay->addWidget(combo_blDriverMaskColor);

    m_blLightSourceLabel = new QLabel(blDetailWidget);
    combo_blLightSource = new QComboBox(blDetailWidget);
    combo_blLightSource->addItems({"SMD", "Filament", "Free"});
    connect(combo_blLightSource, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, onBlConfigChanged](int) {
        onBlConfigChanged(true);
        if (!m_isApplyingArgs && check_blAssemblyEnable && check_blAssemblyEnable->isChecked()
            && !m_origin.isNull() && !m_ledStrips.isEmpty()) {
            autoSuggestLEDs();
        }
    });
    blLay->addWidget(m_blLightSourceLabel);
    blLay->addWidget(combo_blLightSource);

    m_blSmdPkgLabel = new QLabel(blDetailWidget);
    combo_blSmdPackage = new QComboBox(blDetailWidget);
    combo_blSmdPackage->addItems({"0603", "0805", "2835"});
    combo_blSmdPackage->setCurrentIndex(1);
    connect(combo_blSmdPackage, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, onBlConfigChanged](int) {
        onBlConfigChanged(true);
        if (!m_isApplyingArgs && check_blAssemblyEnable && check_blAssemblyEnable->isChecked()
            && !m_origin.isNull() && !m_ledStrips.isEmpty()) {
            autoSuggestLEDs();
        }
    });
    blLay->addWidget(m_blSmdPkgLabel);
    blLay->addWidget(combo_blSmdPackage);

    m_blFilamentRow = new QWidget(blDetailWidget);
    QHBoxLayout *filRowLay = new QHBoxLayout(m_blFilamentRow);
    filRowLay->setContentsMargins(0, 0, 0, 0);
    filRowLay->setSpacing(6);
    check_blFil26 = new QCheckBox(QStringLiteral("26mm"), m_blFilamentRow);
    check_blFil38 = new QCheckBox(QStringLiteral("38mm"), m_blFilamentRow);
    check_blFil53 = new QCheckBox(QStringLiteral("53mm"), m_blFilamentRow);
    check_blFil26->setChecked(true);
    check_blFil38->setChecked(true);
    check_blFil53->setChecked(true);
    auto onFilSpecChanged = [this, onBlConfigChanged](bool) {
        onBlConfigChanged(false);
        if (!m_isApplyingArgs && check_blAssemblyEnable && check_blAssemblyEnable->isChecked()
            && !m_origin.isNull() && !m_ledStrips.isEmpty()) {
            autoSuggestLEDs();
        }
    };
    connect(check_blFil26, &QCheckBox::toggled, this, onFilSpecChanged);
    connect(check_blFil38, &QCheckBox::toggled, this, onFilSpecChanged);
    connect(check_blFil53, &QCheckBox::toggled, this, onFilSpecChanged);
    filRowLay->addWidget(check_blFil26);
    filRowLay->addWidget(check_blFil38);
    filRowLay->addWidget(check_blFil53);
    blLay->addWidget(m_blFilamentRow);

    m_blFixedColorLabel = new QLabel(blDetailWidget);
    combo_blFixedColor = new QComboBox(blDetailWidget);
    combo_blFixedColor->addItems({"Auto", "Warm", "Cool", "Red", "Blue", "Pink", "Green"});
    connect(combo_blFixedColor, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, onBlConfigChanged](int) {
        onBlConfigChanged(false);
        if (!m_isApplyingArgs && check_blAssemblyEnable && check_blAssemblyEnable->isChecked()
            && !m_origin.isNull() && !m_ledStrips.isEmpty()) {
            autoSuggestLEDs();
        }
    });
    blLay->addWidget(m_blFixedColorLabel);
    blLay->addWidget(combo_blFixedColor);

    // 统一目标光源数量滑块（与 s_autoSense 双向同步，消除与「灯光/显示/布灯」中数量滑块的割裂感）
    s_blLedCount = createSlider(QStringLiteral("目标光源数量"), 1, 24, 6, blLay);
    connect(s_blLedCount, &QSlider::valueChanged, this, [this](int v) {
        if (s_autoSense && s_autoSense->value() != v) {
            QSignalBlocker b(s_autoSense);
            s_autoSense->setValue(qBound(s_autoSense->minimum(), v, s_autoSense->maximum()));
            updateSliderLabelText(s_autoSense);
        }
    });
    connect(s_autoSense, &QSlider::valueChanged, this, [this](int v) {
        if (s_blLedCount && v > 0 && s_blLedCount->value() != v) {
            QSignalBlocker b(s_blLedCount);
            s_blLedCount->setValue(qBound(s_blLedCount->minimum(), v, s_blLedCount->maximum()));
            updateSliderLabelText(s_blLedCount);
        }
    });

    m_btnBlAutoLayout = new QPushButton(blDetailWidget);
    m_btnBlAutoLayout->setProperty("accent", true);
    connect(m_btnBlAutoLayout, &QPushButton::clicked, this, [this]() {
        if (check_blAssemblyEnable && !check_blAssemblyEnable->isChecked()) {
            check_blAssemblyEnable->setChecked(true);
        }
        if (s_blLedCount && s_autoSense) {
            QSignalBlocker b(s_autoSense);
            s_autoSense->setValue(qBound(s_autoSense->minimum(), s_blLedCount->value(), s_autoSense->maximum()));
            updateSliderLabelText(s_autoSense);
        }
        autoSuggestLEDs();
    });
    blLay->addWidget(m_btnBlAutoLayout);

    m_blPowerModeLabel = new QLabel(blDetailWidget);
    combo_blPowerMode = new QComboBox(blDetailWidget);
    combo_blPowerMode->addItems({"USB", "Battery"});
    connect(combo_blPowerMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [onBlConfigChanged](int) { onBlConfigChanged(false); });
    blLay->addWidget(m_blPowerModeLabel);
    blLay->addWidget(combo_blPowerMode);

    m_blBatteryPanel = new QWidget(blDetailWidget);
    QVBoxLayout *batLay = new QVBoxLayout(m_blBatteryPanel);
    batLay->setContentsMargins(0, 0, 0, 0);
    batLay->setSpacing(4);
    m_blChargerIcLabel = new QLabel(m_blBatteryPanel);
    combo_blChargerIc = new QComboBox(m_blBatteryPanel);
    combo_blChargerIc->addItems({"TP4056", "TP4057", "LGS4056H"});
    connect(combo_blChargerIc, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [onBlConfigChanged](int) { onBlConfigChanged(false); });
    batLay->addWidget(m_blChargerIcLabel);
    batLay->addWidget(combo_blChargerIc);
    m_blBatteryConnLabel = new QLabel(m_blBatteryPanel);
    combo_blBatteryConn = new QComboBox(m_blBatteryPanel);
    combo_blBatteryConn->addItems({"PH2.0", "MX1.25", "Pads"});
    connect(combo_blBatteryConn, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [onBlConfigChanged](int) { onBlConfigChanged(false); });
    batLay->addWidget(m_blBatteryConnLabel);
    batLay->addWidget(combo_blBatteryConn);
    check_blBatProt = new QCheckBox(m_blBatteryPanel);
    check_blBatProt->setChecked(false);
    connect(check_blBatProt, &QCheckBox::toggled, this, [onBlConfigChanged](bool) { onBlConfigChanged(false); });
    batLay->addWidget(check_blBatProt);
    blLay->addWidget(m_blBatteryPanel);

    m_blControlModeLabel = new QLabel(blDetailWidget);
    combo_blControlMode = new QComboBox(blDetailWidget);
    combo_blControlMode->addItems({"AlwaysOn", "Slide", "Tactile", "TouchSw", "TouchDim"});
    combo_blControlMode->setCurrentIndex(BacklightAssemblyConfig::CapacitiveTouchDimmer);
    connect(combo_blControlMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [onBlConfigChanged](int) { onBlConfigChanged(false); });
    blLay->addWidget(m_blControlModeLabel);
    blLay->addWidget(combo_blControlMode);

    m_blDimmerPanel = new QWidget(blDetailWidget);
    QVBoxLayout *dimLay = new QVBoxLayout(m_blDimmerPanel);
    dimLay->setContentsMargins(0, 0, 0, 0);
    dimLay->setSpacing(4);
    m_blDimmerIcLabel = new QLabel(m_blDimmerPanel);
    combo_blDimmerIc = new QComboBox(m_blDimmerPanel);
    combo_blDimmerIc->addItems({"SGL8022W", "TTP223", "EC190708"});
    connect(combo_blDimmerIc, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [onBlConfigChanged](int) { onBlConfigChanged(false); });
    dimLay->addWidget(m_blDimmerIcLabel);
    dimLay->addWidget(combo_blDimmerIc);
    blLay->addWidget(m_blDimmerPanel);

    m_blPassivePkgLabel = new QLabel(blDetailWidget);
    combo_blPassivePkg = new QComboBox(blDetailWidget);
    combo_blPassivePkg->addItems({"0603", "0805", "1206"});
    combo_blPassivePkg->setCurrentIndex(BacklightAssemblyConfig::Pkg0805);
    connect(combo_blPassivePkg, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [onBlConfigChanged](int) { onBlConfigChanged(false); });
    blLay->addWidget(m_blPassivePkgLabel);
    blLay->addWidget(combo_blPassivePkg);

    m_blUsbEdgeLabel = new QLabel(blDetailWidget);
    combo_blUsbEdge = new QComboBox(blDetailWidget);
    combo_blUsbEdge->addItems({"B", "R", "L", "T"});
    connect(combo_blUsbEdge, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [onBlConfigChanged](int) { onBlConfigChanged(false); });
    blLay->addWidget(m_blUsbEdgeLabel);
    blLay->addWidget(combo_blUsbEdge);
    s_blUsbPos = createSlider(QStringLiteral("USB 接口沿边位置 (%)"), 15, 85, 50, blLay);
    connect(s_blUsbPos, &QSlider::valueChanged, this, [onBlConfigChanged](int) { onBlConfigChanged(false); });

    m_blCtrlPosPanel = new QWidget(blDetailWidget);
    QVBoxLayout *ctrlPosLay = new QVBoxLayout(m_blCtrlPosPanel);
    ctrlPosLay->setContentsMargins(0, 0, 0, 0);
    ctrlPosLay->setSpacing(4);
    m_blCtrlEdgeLabel = new QLabel(m_blCtrlPosPanel);
    combo_blCtrlEdge = new QComboBox(m_blCtrlPosPanel);
    combo_blCtrlEdge->addItems({"B", "R", "L", "T"});
    combo_blCtrlEdge->setCurrentIndex(BacklightAssemblyConfig::EdgeRight);
    connect(combo_blCtrlEdge, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [onBlConfigChanged](int) { onBlConfigChanged(false); });
    ctrlPosLay->addWidget(m_blCtrlEdgeLabel);
    ctrlPosLay->addWidget(combo_blCtrlEdge);
    s_blCtrlPos = createSlider(QStringLiteral("开关/触摸沿边位置 (%)"), 15, 85, 65, ctrlPosLay);
    connect(s_blCtrlPos, &QSlider::valueChanged, this, [onBlConfigChanged](int) { onBlConfigChanged(false); });
    blLay->addWidget(m_blCtrlPosPanel);

    m_blPanelizeLabel = new QLabel(blDetailWidget);
    combo_blPanelize = new QComboBox(blDetailWidget);
    combo_blPanelize->addItems({"Dual", "Stamp", "VCut"});
    connect(combo_blPanelize, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [onBlConfigChanged](int) { onBlConfigChanged(false); });
    blLay->addWidget(m_blPanelizeLabel);
    blLay->addWidget(combo_blPanelize);

    m_blSummaryLabel = new QLabel(blDetailWidget);
    m_blSummaryLabel->setWordWrap(true);
    m_blSummaryLabel->setStyleSheet(QStringLiteral(
        "QLabel { color: #DCDCDC; background-color: #232323; border: 1px solid #3D3D3D; border-radius: 6px; padding: 6px 8px; font-size: 11px; }"));
    blLay->addWidget(m_blSummaryLabel);

    m_btnBlSimulate = new QPushButton(blDetailWidget);
    m_btnBlSimulate->setProperty("accent", true);
    connect(m_btnBlSimulate, &QPushButton::clicked, this, &MainWindow::openBacklightSimDialog);
    blLay->addWidget(m_btnBlSimulate);

    blGroupLayout->addWidget(blDetailWidget);
    ctrl->addWidget(group_blAssembly);
    blDetailWidget->setMaximumHeight(0);
    blDetailWidget->hide();
    m_collapsibleGroups.insert(group_blAssembly, blDetailWidget);
    m_groupToggleCheckbox.insert(group_blAssembly, check_blAssemblyEnable);
    group_blAssembly->installEventFilter(this);
    connect(check_blAssemblyEnable, &QCheckBox::toggled, this, [this, blDetailWidget, onBlConfigChanged](bool enabled) {
        toggleContent(blDetailWidget, enabled);
        onBlConfigChanged(enabled);
    });
    updateBacklightAssemblyControlState();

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

    m_colorSilkEdgeHintLabel = new QLabel;
    m_colorSilkEdgeHintLabel->setWordWrap(true);
    m_colorSilkEdgeHintLabel->setStyleSheet("QLabel { color: #f0c36d; font-size: 12px; padding: 2px 0px; }");
    m_colorSilkEdgeHintLabel->setVisible(false);
    edgeDetailLayout->addWidget(m_colorSilkEdgeHintLabel);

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
        // 当使用金属勾线或处于彩色丝印模式时，自动反色范围不可用；裸露金属勾线仅在使用金属时显示
        if (check_useMetalEdge) {
            const bool useMetal = check_useMetalEdge->isChecked();
            s_autoInvert->setEnabled(!isColorSilkMode() && !useMetal);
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

    btn_exportEprj3 = new QPushButton;
    btn_exportEprj3->setEnabled(false);
    btn_exportEprj3->setMinimumHeight(34);
    connect(btn_exportEprj3, &QPushButton::clicked, this, &MainWindow::exportEprj3Project);
    actionsContentLayout->addWidget(btn_exportEprj3);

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
    m_noWheelFilter = new NoWheelEventFilter(this);
    for (QSlider* s : ctrlContainer->findChildren<QSlider*>()) {
        s->installEventFilter(m_noWheelFilter);
    }
    for (QComboBox* c : ctrlContainer->findChildren<QComboBox*>()) {
        c->installEventFilter(m_noWheelFilter);
    }
    updateControlWidth();
    QScroller::grabGesture(ctrlScroll->viewport(), QScroller::TouchGesture); // 触摸屏/触控板拖拽滚动

    // 预览区与参数区之间放可拖动分隔条：鼠标拖动边界即可调整两区宽度（位置持久化）。
    QWidget *leftPanel = new QWidget;
    leftPanel->setLayout(leftLayout);
    m_leftPanelWidget = leftPanel;
    m_mainSplitter = new QSplitter(Qt::Horizontal, central);
    m_mainSplitter->setChildrenCollapsible(false);
    m_mainSplitter->setHandleWidth(6);
    m_mainSplitter->addWidget(leftPanel);
    m_mainSplitter->addWidget(ctrlScroll);
    m_mainSplitter->setStretchFactor(0, 4);
    m_mainSplitter->setStretchFactor(1, 1);
    m_mainSplitter->setSizes({820, 360});
    connect(m_mainSplitter, &QSplitter::splitterMoved, this, [this](int, int) {
        if (m_tutorial && m_tutorial->isActive()) m_tutorial->refreshGeometryAndStatus();
    });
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
    m_editCropAction = m_fileMenu->addAction(QString());
    m_editCropAction->setEnabled(false);
    connect(m_editCropAction, &QAction::triggered, this, [this]() {
        openBoardCropDialog(/*forceDoubleSided=*/false, activeSideIndex(), /*preserveBackControls=*/true);
    });
    action_exportLayers = m_fileMenu->addAction(QString());
    action_exportLayers->setEnabled(false);
    connect(action_exportLayers, &QAction::triggered, this, &MainWindow::exportLayers);
    action_exportEprj3 = m_fileMenu->addAction(QString());
    action_exportEprj3->setEnabled(false);
    connect(action_exportEprj3, &QAction::triggered, this, &MainWindow::exportEprj3Project);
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
        connect(act, &QAction::triggered, this, [this, s]() {
            QSettings().setValue(QStringLiteral("ui/scale"), s);
            QFont f;
            f.setFamily(QStringLiteral("Microsoft YaHei"));
            f.setPixelSize(qMax(8, qRound(13.0 * s)));
            f.setHintingPreference(QFont::PreferNoHinting);
            qApp->setFont(f);
            if (m_tutorial) m_tutorial->refreshTexts();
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
        if (!current2DDisplayComposite().isNull()) updateCompositePreview(current2DDisplayComposite());
        for (auto it = m_layerPreviewStates.begin(); it != m_layerPreviewStates.end(); ++it)
            if (!it.key()->isHidden()) updateLayerPreview(it.key(), m_previewLayers.value(m_layerPreviewKeys.value(it.key())), it.value());
        m_3dDirty = true;
        if (m_previewMode == PreviewMode::Mode3D) sync3DPreview(true);
        if (!m_origin.isNull() && !m_isApplyingArgs) renderBothSidesIfSharedChanged();
    });

    // 提高兼容性：在原本丝印直接接触基材处，中间保留阻焊层（丝印下面加阻焊），呈现效果不变但会降低透光能力。
    action_compatMode = m_optionMenu->addAction(QString());
    action_compatMode->setCheckable(true);
    m_compatMode = QSettings().value(QStringLiteral("render/improveCompatibility"), false).toBool();
    action_compatMode->setChecked(m_compatMode);
    connect(action_compatMode, &QAction::toggled, this, [this](bool enabled) {
        m_compatMode = enabled;
        QSettings().setValue(QStringLiteral("render/improveCompatibility"), enabled);
        if (enabled && !m_isApplyingArgs) {
            QMessageBox::information(
                this,
                AppLang::tr("提高兼容性", "Improve Compatibility"),
                AppLang::tr(
                    "已开启「提高兼容性」：\n\n"
                    "原本丝印底下直接接基材的区域，现将改为中间加上阻焊层（丝印下面加阻焊），\n"
                    "画面呈现效果保持不变。\n\n"
                    "⚠ 注意：该选项可提高部分板厂工艺与 DRC 兼容性，但会降低透光艺术画的透光能力。",
                    "\"Improve Compatibility\" is enabled:\n\n"
                    "Solder mask will be kept underneath silkscreen instead of exposing bare substrate.\n"
                    "The visual preview remains identical.\n\n"
                    "⚠ Note: This improves fabrication/DRC compatibility, but reduces backlight translucency."));
        }
        if (!m_origin.isNull() && !m_isApplyingArgs) renderBothSidesIfSharedChanged();
    });

    // 颜色设置：自定义沉金/OSP/喷锡/裸露基材显示色值（本地持久化，与 .pcblg 工程无关）
    m_colorAction = m_optionMenu->addAction(QString());
    connect(m_colorAction, &QAction::triggered, this, &MainWindow::openColorSettingsDialog);

    // 3D 灯光设置：主光/环境光/角度/色温/背面 LED 透光亮度与暗室模式（本地持久化，实时预览）
    m_3dLightingAction = m_optionMenu->addAction(QString());
    connect(m_3dLightingAction, &QAction::triggered, this, &MainWindow::open3DLightingSettingsDialog);

    m_optionMenu->addSeparator();

    // 新手调参引导教程：支持基础透光教程与彩色双面进阶教程，随时可手动重开
    m_tutorialMenu = m_optionMenu->addMenu(QString());
    m_tutorialAction = m_tutorialMenu->addAction(QString());
    connect(m_tutorialAction, &QAction::triggered, this, [this]() { startTutorial(true, 0); });
    m_tutorialColorDoubleAction = m_tutorialMenu->addAction(QString());
    connect(m_tutorialColorDoubleAction, &QAction::triggered, this, [this]() { startColorDoubleSidedTutorial(0); });

    // 欢迎页与关于（版本号 / QQ 交流群 / GitHub 仓库地址）
    m_welcomeAction = m_optionMenu->addAction(QString());
    connect(m_welcomeAction, &QAction::triggered, this, [this]() { showWelcomeDialog(true); });

    // 重置所有本地设置（界面缩放 / 语言 / 自定义色值 / 欢迎页 / 新手引导记录）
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
        if (!m_origin.isNull()) renderBothSidesIfSharedChanged(); // 有图时立即重新渲染应用新色值
    }
}

void MainWindow::saveCurrent3DLightingSettings() const {
    if (!m_pcb3dWidget) return;
    const auto ls = m_pcb3dWidget->lightingSettings();
    QSettings s;
    s.setValue(QStringLiteral("light3d/keyIntensity"), ls.keyIntensityPct);
    s.setValue(QStringLiteral("light3d/fillIntensity"), ls.fillIntensityPct);
    s.setValue(QStringLiteral("light3d/rimIntensity"), ls.rimIntensityPct);
    s.setValue(QStringLiteral("light3d/azimuth"), ls.lightAzimuthDeg);
    s.setValue(QStringLiteral("light3d/elevation"), ls.lightElevationDeg);
    s.setValue(QStringLiteral("light3d/colorTempK"), ls.colorTempK);
    s.setValue(QStringLiteral("light3d/ambientIntensity"), ls.ambientIntensityPct);
    s.setValue(QStringLiteral("light3d/envIntensity"), ls.envIntensityPct);
    s.setValue(QStringLiteral("light3d/envRotation"), ls.envRotationDeg);
    s.setValue(QStringLiteral("light3d/ambientTempK"), ls.ambientTempK);
    s.setValue(QStringLiteral("light3d/metalReflect"), ls.metalReflectPct);
    s.setValue(QStringLiteral("light3d/metalGloss"), ls.metalGlossPct);
    s.setValue(QStringLiteral("light3d/maskReflect"), ls.maskReflectPct);
    s.setValue(QStringLiteral("light3d/maskGloss"), ls.maskGlossPct);
    s.setValue(QStringLiteral("light3d/silkReflect"), ls.silkReflectPct);
    s.setValue(QStringLiteral("light3d/silkGloss"), ls.silkGlossPct);
    s.setValue(QStringLiteral("light3d/bareReflect"), ls.bareReflectPct);
    s.setValue(QStringLiteral("light3d/bareGloss"), ls.bareGlossPct);
    s.setValue(QStringLiteral("light3d/ledBacklightGain"), ls.ledBacklightGainPct);
    s.setValue(QStringLiteral("light3d/autoDimOnLed"), ls.autoDimOnLed);
    s.setValue(QStringLiteral("light3d/autoDimLevel"), ls.autoDimLevelPct);
    s.setValue(QStringLiteral("light3d/exposure"), ls.exposurePct);
    s.setValue(QStringLiteral("light3d/reliefStrength"), ls.reliefStrengthPct);
    s.setValue(QStringLiteral("light3d/bgBrightness"), ls.bgBrightnessPct);
    s.sync();
}

void MainWindow::open3DLightingSettingsDialog() {
    if (!m_pcb3dWidget) return;

    // 若已打开该悬浮设置面板，直接前置激活（不改动教程卡片的用户缩放设置）
    if (m_3dLightingDialog) {
        m_3dLightingDialog->show();
        m_3dLightingDialog->raise();
        m_3dLightingDialog->activateWindow();
        return;
    }

    // 已载入图片且当前在 2D 模式时，自动切到 3D 预览以便边调边看
    if (!m_origin.isNull() && m_previewMode != PreviewMode::Mode3D) {
        setPreviewMode(PreviewMode::Mode3D);
    }

    auto *dlg = new QDialog(this, Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
    m_3dLightingDialog = dlg;
    dlg->setObjectName(QStringLiteral("dialog3DLighting"));
    dlg->setAttribute(Qt::WA_DeleteOnClose, true);
    dlg->setModal(false); // 非模态悬浮窗：可边拖滑杆边旋转/缩放 3D 板体
    dlg->setWindowTitle(AppLang::tr("3D 灯光与材质设置", "3D Lighting & Material Settings"));
    dlg->setMinimumWidth(520);

    auto original = std::make_shared<Pcb3DPreviewWidget::LightingSettings>(m_pcb3dWidget->lightingSettings());
    auto working  = std::make_shared<Pcb3DPreviewWidget::LightingSettings>(*original);
    auto committed = std::make_shared<bool>(false);

    QVBoxLayout *root = new QVBoxLayout(dlg);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(10);

    // 1. 顶部快捷预设栏（5 套摄影棚与材质预设）
    QLabel *presetTitle = new QLabel(AppLang::tr("影棚与材质快捷预设：", "Studio & Material Presets:"), dlg);
    root->addWidget(presetTitle);

    QHBoxLayout *presetRow = new QHBoxLayout;
    presetRow->setSpacing(6);
    auto *btnStudio  = new QPushButton(AppLang::tr("标准摄影棚", "Studio"), dlg);
    auto *btnDark    = new QPushButton(AppLang::tr("暗室赏灯", "Dark Room"), dlg);
    auto *btnBright  = new QPushButton(AppLang::tr("明亮展示", "Bright"), dlg);
    auto *btnDrama   = new QPushButton(AppLang::tr("冷暖大片", "Warm/Cool"), dlg);
    auto *btnMatteAu = new QPushButton(AppLang::tr("哑光黑金", "Matte+Gold"), dlg);
    btnStudio->setObjectName(QStringLiteral("preset3DStudio"));
    btnDark->setObjectName(QStringLiteral("preset3DDarkRoom"));
    btnBright->setObjectName(QStringLiteral("preset3DBright"));
    btnDrama->setObjectName(QStringLiteral("preset3DDramatic"));
    btnMatteAu->setObjectName(QStringLiteral("preset3DMatteGold"));
    for (QPushButton *b : {btnStudio, btnDark, btnBright, btnDrama, btnMatteAu}) {
        b->setMinimumHeight(28);
        presetRow->addWidget(b);
    }
    root->addLayout(presetRow);

    // 2. 分页专业控制台
    auto *tabs = new QTabWidget(dlg);
    tabs->setObjectName(QStringLiteral("tab3DLighting"));
    root->addWidget(tabs, 1);

    struct BoundControl {
        QSlider *slider = nullptr;
        QSpinBox *spin = nullptr;
        std::function<int()> getter;
        std::function<void(int)> setter;
    };
    auto bindings = std::make_shared<QVector<BoundControl>>();

    auto applyWorkingTo3D = [this, working]() {
        if (m_pcb3dWidget) m_pcb3dWidget->setLightingSettings(*working);
    };

    auto addSliderRow = [&](QGridLayout *grid, int row, const QString& title, const QString& tooltip,
                            int minV, int maxV, int step, const QString& suffix,
                            std::function<int()> getter, std::function<void(int)> setter) -> std::pair<QSlider*, QSpinBox*> {
        auto *lbl = new QLabel(title, dlg);
        lbl->setMinimumWidth(148);
        if (!tooltip.isEmpty()) lbl->setToolTip(tooltip);

        auto *sld = new QSlider(Qt::Horizontal, dlg);
        sld->setRange(minV, maxV);
        sld->setSingleStep(step);
        sld->setPageStep(qMax(step * 5, (maxV - minV) / 10));
        sld->setValue(getter());
        if (!tooltip.isEmpty()) sld->setToolTip(tooltip);

        auto *spn = new QSpinBox(dlg);
        spn->setRange(minV, maxV);
        spn->setSingleStep(step);
        spn->setSuffix(suffix);
        spn->setMinimumWidth(82);
        spn->setAlignment(Qt::AlignRight);
        spn->setValue(getter());
        if (!tooltip.isEmpty()) spn->setToolTip(tooltip);

        grid->addWidget(lbl, row, 0);
        grid->addWidget(sld, row, 1);
        grid->addWidget(spn, row, 2);

        QObject::connect(sld, &QSlider::valueChanged, dlg, [spn, setter, applyWorkingTo3D](int v) {
            if (spn->value() != v) {
                QSignalBlocker b(spn);
                spn->setValue(v);
            }
            setter(v);
            applyWorkingTo3D();
        });
        QObject::connect(spn, QOverload<int>::of(&QSpinBox::valueChanged), dlg, [sld, setter, applyWorkingTo3D](int v) {
            if (sld->value() != v) {
                QSignalBlocker b(sld);
                sld->setValue(v);
            }
            setter(v);
            applyWorkingTo3D();
        });

        bindings->append({sld, spn, getter, setter});
        return {sld, spn};
    };

    // ---------------- Tab 1: 光源与环境 (Direct Three-Point + Studio IBL) ----------------
    QWidget *tabLights = new QWidget(tabs);
    QVBoxLayout *lightsLay = new QVBoxLayout(tabLights);
    lightsLay->setContentsMargins(10, 10, 10, 10);
    lightsLay->setSpacing(10);

    QGroupBox *grpDirect = new QGroupBox(AppLang::tr("三点直接光源（主光 / 补光 / 轮廓光）", "Three-Point Direct Lighting"), tabLights);
    QGridLayout *directGrid = new QGridLayout(grpDirect);
    directGrid->setHorizontalSpacing(10);
    directGrid->setVerticalSpacing(6);
    directGrid->setColumnStretch(1, 1);

    addSliderRow(directGrid, 0, AppLang::tr("主光亮度", "Key Intensity"),
                 AppLang::tr("主方向光源照度（决定主高光与铜厚阴影对比）", "Primary directional key light radiance"),
                 0, 200, 5, QStringLiteral(" %"),
                 [working]() { return working->keyIntensityPct; },
                 [working](int v) { working->keyIntensityPct = v; });
    auto azPair = addSliderRow(directGrid, 1, AppLang::tr("主光水平角", "Key Azimuth"),
                 AppLang::tr("主光绕板体水平方位角（也可以在 3D 画面按住 Shift+左键 拖动）", "Horizontal key light angle (or Shift+Left-drag in 3D)"),
                 -180, 180, 2, QStringLiteral("°"),
                 [working]() { return working->lightAzimuthDeg; },
                 [working](int v) { working->lightAzimuthDeg = v; });
    auto elPair = addSliderRow(directGrid, 2, AppLang::tr("主光俯仰角", "Key Elevation"),
                 AppLang::tr("主光仰角：低角度更凸显 35μm 铜厚微起伏与侧光质感", "Vertical elevation: lower angles accentuate 35um copper relief"),
                 5, 85, 1, QStringLiteral("°"),
                 [working]() { return working->lightElevationDeg; },
                 [working](int v) { working->lightElevationDeg = v; });
    addSliderRow(directGrid, 3, AppLang::tr("主光色温", "Key Color Temp"),
                 AppLang::tr("2700K 暖钨丝 ~ 5800K 标准日光 ~ 9000K 冷白光", "2700K warm tungsten to 9000K cool daylight"),
                 2700, 9000, 100, QStringLiteral(" K"),
                 [working]() { return working->colorTempK; },
                 [working](int v) { working->colorTempK = v; });
    addSliderRow(directGrid, 4, AppLang::tr("补光亮度 (Fill)", "Fill Light"),
                 AppLang::tr("主光对侧柔光补照，提亮暗部避免死黑", "Opposite-side fill light to soften shadows"),
                 0, 200, 5, QStringLiteral(" %"),
                 [working]() { return working->fillIntensityPct; },
                 [working](int v) { working->fillIntensityPct = v; });
    addSliderRow(directGrid, 5, AppLang::tr("轮廓光亮度 (Rim)", "Rim Light"),
                 AppLang::tr("掠射轮廓光，勾勒金属边缘与铜层微坡面高光", "Grazing rim light accentuating metal bevels and relief"),
                 0, 200, 5, QStringLiteral(" %"),
                 [working]() { return working->rimIntensityPct; },
                 [working](int v) { working->rimIntensityPct = v; });
    lightsLay->addWidget(grpDirect);

    QGroupBox *grpEnv = new QGroupBox(AppLang::tr("环境光与影棚 IBL 反射", "Ambient & Studio IBL Environment"), tabLights);
    QGridLayout *envGrid = new QGridLayout(grpEnv);
    envGrid->setHorizontalSpacing(10);
    envGrid->setVerticalSpacing(6);
    envGrid->setColumnStretch(1, 1);

    addSliderRow(envGrid, 0, AppLang::tr("环境漫射亮度", "Ambient Diffuse"),
                 AppLang::tr("控制整体基础漫射环境光照度", "Overall diffuse ambient light intensity"),
                 0, 200, 5, QStringLiteral(" %"),
                 [working]() { return working->ambientIntensityPct; },
                 [working](int v) { working->ambientIntensityPct = v; });
    addSliderRow(envGrid, 1, AppLang::tr("影棚环境反射 (IBL)", "Studio IBL Reflection"),
                 AppLang::tr("控制模拟影棚柔光箱在金属与油墨上的镜面反射强度", "Studio HDRI softbox specular reflection intensity"),
                 0, 200, 5, QStringLiteral(" %"),
                 [working]() { return working->envIntensityPct; },
                 [working](int v) { working->envIntensityPct = v; });
    addSliderRow(envGrid, 2, AppLang::tr("影棚反光旋转", "IBL Rotation"),
                 AppLang::tr("水平旋转影棚柔光箱，使沉金/喷锡金属扫光带随心移动", "Rotate studio HDRI lightboxes to sweep reflections across metal"),
                 -180, 180, 5, QStringLiteral("°"),
                 [working]() { return working->envRotationDeg; },
                 [working](int v) { working->envRotationDeg = v; });
    addSliderRow(envGrid, 3, AppLang::tr("环境光色温", "Ambient Color Temp"),
                 AppLang::tr("独立调节环境与补光色温，可搭配主光做出冷暖电影感对比", "Independent ambient/fill color temp for warm-vs-cool contrast"),
                 3000, 9000, 100, QStringLiteral(" K"),
                 [working]() { return working->ambientTempK; },
                 [working](int v) { working->ambientTempK = v; });
    lightsLay->addWidget(grpEnv);
    lightsLay->addStretch();

    // ---------------- Tab 2: 各层材质反射率 (Per-Layer Reflectance & Gloss) ----------------
    QWidget *tabLayers = new QWidget(tabs);
    QVBoxLayout *layersLay = new QVBoxLayout(tabLayers);
    layersLay->setContentsMargins(10, 10, 10, 10);
    layersLay->setSpacing(8);

    auto *layerNote = new QLabel(
        AppLang::tr("独立控制 PCB 各物理层的反射率（0%=哑光，100%=物理标准，200%=高反光）与表面光滑度（越高越镜面）：",
                    "Independently control each PCB layer's reflectance (0%=matte, 100%=physical, 200%=high gloss) and glossiness:"),
        tabLayers);
    layerNote->setWordWrap(true);
    layerNote->setStyleSheet(QStringLiteral("QLabel { color: #a8a8a8; font-size: 12px; }"));
    layersLay->addWidget(layerNote);

    auto addLayerGroup = [&](const QString& groupTitle,
                             const QString& refLabel, const QString& glossLabel,
                             std::function<int()> getR, std::function<void(int)> setR,
                             std::function<int()> getG, std::function<void(int)> setG) {
        QGroupBox *g = new QGroupBox(groupTitle, tabLayers);
        QGridLayout *gl = new QGridLayout(g);
        gl->setHorizontalSpacing(10);
        gl->setVerticalSpacing(5);
        gl->setColumnStretch(1, 1);
        addSliderRow(gl, 0, refLabel, QString(), 0, 200, 5, QStringLiteral(" %"), getR, setR);
        addSliderRow(gl, 1, glossLabel, QString(), 0, 100, 2, QStringLiteral(" %"), getG, setG);
        layersLay->addWidget(g);
    };

    addLayerGroup(
        AppLang::tr("裸露金属层（沉金 / 喷锡 / OSP）", "Exposed Metal Layer (ENIG / HASL / OSP)"),
        AppLang::tr("金属层反射率", "Metal Reflectance"),
        AppLang::tr("金属层光滑度", "Metal Glossiness"),
        [working]() { return working->metalReflectPct; }, [working](int v) { working->metalReflectPct = v; },
        [working]() { return working->metalGlossPct; },   [working](int v) { working->metalGlossPct = v; });

    addLayerGroup(
        AppLang::tr("阻焊油墨层（Solder Mask）", "Solder Mask Layer"),
        AppLang::tr("阻焊层反射率", "Mask Reflectance"),
        AppLang::tr("阻焊层光滑度", "Mask Glossiness"),
        [working]() { return working->maskReflectPct; }, [working](int v) { working->maskReflectPct = v; },
        [working]() { return working->maskGlossPct; },   [working](int v) { working->maskGlossPct = v; });

    addLayerGroup(
        AppLang::tr("丝印层（普通丝印 / 彩色丝印）", "Silkscreen Layer (Normal / Color UV)"),
        AppLang::tr("丝印层反射率", "Silkscreen Reflectance"),
        AppLang::tr("丝印层光滑度", "Silkscreen Glossiness"),
        [working]() { return working->silkReflectPct; }, [working](int v) { working->silkReflectPct = v; },
        [working]() { return working->silkGlossPct; },   [working](int v) { working->silkGlossPct = v; });

    addLayerGroup(
        AppLang::tr("裸露基材层（FR-4 玻纤板）", "Bare FR-4 Substrate Layer"),
        AppLang::tr("基材层反射率", "Substrate Reflectance"),
        AppLang::tr("基材层光滑度", "Substrate Glossiness"),
        [working]() { return working->bareReflectPct; }, [working](int v) { working->bareReflectPct = v; },
        [working]() { return working->bareGlossPct; },   [working](int v) { working->bareGlossPct = v; });
    layersLay->addStretch();

    // ---------------- Tab 3: 透光与渲染细节 (Backlight & Rendering) ----------------
    QWidget *tabRender = new QWidget(tabs);
    QVBoxLayout *renderLay = new QVBoxLayout(tabRender);
    renderLay->setContentsMargins(10, 10, 10, 10);
    renderLay->setSpacing(10);

    QGroupBox *grpBack = new QGroupBox(AppLang::tr("背面 LED 透光控制（透光艺术画模式）", "Rear LED Backlight Control"), tabRender);
    QGridLayout *backGrid = new QGridLayout(grpBack);
    backGrid->setHorizontalSpacing(10);
    backGrid->setVerticalSpacing(8);
    backGrid->setColumnStretch(1, 1);

    addSliderRow(backGrid, 0, AppLang::tr("背面 LED 透光亮度", "LED Backlight Gain"),
                 AppLang::tr("放大或柔和正面 FR-4 开窗与丝印的透光亮度（始终保持锐利无雾感）", "Scales front optical backlight transmission (always crisp, zero fog)"),
                 50, 300, 5, QStringLiteral(" %"),
                 [working]() { return working->ledBacklightGainPct; },
                 [working](int v) { working->ledBacklightGainPct = v; });

    auto *chkAutoDim = new QCheckBox(
        AppLang::tr("点亮背面 LED 时自动压暗环境光（让正面透光对比更醒目）",
                    "Auto-dim room light when rear LEDs are active (enhances front backlight contrast)"),
        grpBack);
    chkAutoDim->setChecked(working->autoDimOnLed);
    backGrid->addWidget(chkAutoDim, 1, 0, 1, 3);

    auto dimPair = addSliderRow(backGrid, 2, AppLang::tr("自动压暗保留亮度", "Auto-Dim Room Level"),
                 AppLang::tr("开启自动压暗时，环境光压低到的目标比例（越低越接近暗室效果）", "Remaining room brightness ratio when LEDs are lit"),
                 10, 90, 2, QStringLiteral(" %"),
                 [working]() { return working->autoDimLevelPct; },
                 [working](int v) { working->autoDimLevelPct = v; });
    dimPair.first->setEnabled(working->autoDimOnLed);
    dimPair.second->setEnabled(working->autoDimOnLed);
    renderLay->addWidget(grpBack);

    QGroupBox *grpDetail = new QGroupBox(AppLang::tr("渲染曝光与物理细节", "Exposure & Physical Detail"), tabRender);
    QGridLayout *detailGrid = new QGridLayout(grpDetail);
    detailGrid->setHorizontalSpacing(10);
    detailGrid->setVerticalSpacing(6);
    detailGrid->setColumnStretch(1, 1);

    addSliderRow(detailGrid, 0, AppLang::tr("全局渲染曝光", "Global Exposure"),
                 AppLang::tr("整体曝光倍增（在 ACES 电影色调映射前生效）", "Overall scene exposure multiplier before ACES tone mapping"),
                 50, 200, 5, QStringLiteral(" %"),
                 [working]() { return working->exposurePct; },
                 [working](int v) { working->exposurePct = v; });
    addSliderRow(detailGrid, 1, AppLang::tr("35 μm 铜厚微起伏", "35 um Copper Relief"),
                 AppLang::tr("控制 1oz 铜层在阻焊与丝印下形成的微高度起伏强弱（0%=完全平面）", "Strength of 35um buried copper micro-parallax & normal relief"),
                 0, 200, 5, QStringLiteral(" %"),
                 [working]() { return working->reliefStrengthPct; },
                 [working](int v) { working->reliefStrengthPct = v; });
    addSliderRow(detailGrid, 2, AppLang::tr("3D 影棚背景亮度", "3D Backdrop Brightness"),
                 AppLang::tr("调节 3D 视口影棚渐变背景的明暗（0%=纯黑暗室背景）", "Brightness of the 3D studio radial backdrop"),
                 0, 200, 5, QStringLiteral(" %"),
                 [working]() { return working->bgBrightnessPct; },
                 [working](int v) { working->bgBrightnessPct = v; });
    renderLay->addWidget(grpDetail);
    renderLay->addStretch();

    tabs->addTab(tabLights, AppLang::tr("光源与环境", "Lights & Studio"));
    tabs->addTab(tabLayers, AppLang::tr("各层材质反射率", "Layer Reflectance"));
    tabs->addTab(tabRender, AppLang::tr("透光与画面", "Backlight & Render"));

    auto syncAllWidgetsFromWorking = [bindings, chkAutoDim, dimPair, working, applyWorkingTo3D]() {
        for (const BoundControl &bc : *bindings) {
            const int v = bc.getter();
            QSignalBlocker b1(bc.slider), b2(bc.spin);
            bc.slider->setValue(v);
            bc.spin->setValue(v);
        }
        {
            QSignalBlocker b(chkAutoDim);
            chkAutoDim->setChecked(working->autoDimOnLed);
        }
        dimPair.first->setEnabled(working->autoDimOnLed);
        dimPair.second->setEnabled(working->autoDimOnLed);
        applyWorkingTo3D();
    };

    QObject::connect(chkAutoDim, &QCheckBox::toggled, dlg, [working, dimPair, applyWorkingTo3D](bool on) {
        working->autoDimOnLed = on;
        dimPair.first->setEnabled(on);
        dimPair.second->setEnabled(on);
        applyWorkingTo3D();
    });

    // 与 3D 视口 Shift+左键 实时双向同步光源角度
    QObject::connect(m_pcb3dWidget, &Pcb3DPreviewWidget::lightingSettingsChanged, dlg, [this, working, azPair, elPair]() {
        if (!m_pcb3dWidget) return;
        const auto cur = m_pcb3dWidget->lightingSettings();
        working->lightAzimuthDeg = cur.lightAzimuthDeg;
        working->lightElevationDeg = cur.lightElevationDeg;
        QSignalBlocker b1(azPair.first), b2(azPair.second), b3(elPair.first), b4(elPair.second);
        azPair.first->setValue(cur.lightAzimuthDeg);
        azPair.second->setValue(cur.lightAzimuthDeg);
        elPair.first->setValue(cur.lightElevationDeg);
        elPair.second->setValue(cur.lightElevationDeg);
    });

    // 5 套预设参数
    QObject::connect(btnStudio, &QPushButton::clicked, dlg, [working, syncAllWidgetsFromWorking]() {
        *working = Pcb3DPreviewWidget::LightingSettings{};
        syncAllWidgetsFromWorking();
    });
    QObject::connect(btnDark, &QPushButton::clicked, dlg, [this, working, syncAllWidgetsFromWorking]() {
        *working = Pcb3DPreviewWidget::LightingSettings{};
        working->keyIntensityPct = 38;
        working->fillIntensityPct = 24;
        working->rimIntensityPct = 58;
        working->lightAzimuthDeg = 42;
        working->lightElevationDeg = 34;
        working->colorTempK = 5600;
        working->ambientIntensityPct = 18;
        working->envIntensityPct = 42;
        working->ledBacklightGainPct = 195;
        working->autoDimOnLed = true;
        working->autoDimLevelPct = 26;
        working->bgBrightnessPct = 28;
        syncAllWidgetsFromWorking();
        m_tut.appliedDarkRoomPreset = true;
        if (m_tutorial && m_tutorial->isActive()) {
            m_tutorial->refreshGeometryAndStatus();
        }
    });
    QObject::connect(btnBright, &QPushButton::clicked, dlg, [working, syncAllWidgetsFromWorking]() {
        *working = Pcb3DPreviewWidget::LightingSettings{};
        working->keyIntensityPct = 142;
        working->fillIntensityPct = 128;
        working->rimIntensityPct = 115;
        working->lightAzimuthDeg = 28;
        working->lightElevationDeg = 48;
        working->colorTempK = 6200;
        working->ambientIntensityPct = 132;
        working->envIntensityPct = 135;
        working->ledBacklightGainPct = 165;
        working->autoDimOnLed = false;
        working->exposurePct = 108;
        working->bgBrightnessPct = 128;
        syncAllWidgetsFromWorking();
    });
    QObject::connect(btnDrama, &QPushButton::clicked, dlg, [working, syncAllWidgetsFromWorking]() {
        *working = Pcb3DPreviewWidget::LightingSettings{};
        working->keyIntensityPct = 140;
        working->fillIntensityPct = 85;
        working->rimIntensityPct = 160;
        working->lightAzimuthDeg = -40;
        working->lightElevationDeg = 30;
        working->colorTempK = 3500;
        working->ambientIntensityPct = 68;
        working->envIntensityPct = 135;
        working->envRotationDeg = 48;
        working->ambientTempK = 7800;
        working->metalReflectPct = 135;
        working->metalGlossPct = 90;
        working->reliefStrengthPct = 135;
        working->ledBacklightGainPct = 180;
        syncAllWidgetsFromWorking();
    });
    QObject::connect(btnMatteAu, &QPushButton::clicked, dlg, [working, syncAllWidgetsFromWorking]() {
        *working = Pcb3DPreviewWidget::LightingSettings{};
        working->keyIntensityPct = 120;
        working->rimIntensityPct = 140;
        working->envIntensityPct = 135;
        working->metalReflectPct = 150;
        working->metalGlossPct = 94;
        working->maskReflectPct = 22;
        working->maskGlossPct = 20;
        working->silkReflectPct = 30;
        working->silkGlossPct = 25;
        working->bareReflectPct = 40;
        working->bareGlossPct = 20;
        working->reliefStrengthPct = 125;
        syncAllWidgetsFromWorking();
    });

    // 底部提示 + 操作按钮
    QLabel *tip = new QLabel(
        AppLang::tr("提示：本窗口可边看边调（不遮挡左侧 3D 视口）；在 3D 画面可左键旋转、滚轮缩放、Shift+左键实时拖光源方向。",
                    "Tip: Non-blocking live panel—orbit/zoom or Shift+Left-drag the light in 3D while adjusting sliders."),
        dlg);
    tip->setWordWrap(true);
    tip->setStyleSheet(QStringLiteral("QLabel { color: #9a9a9a; font-size: 12px; }"));
    root->addWidget(tip);

    QDialogButtonBox *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dlg);
    QPushButton *resetBtn = bb->addButton(AppLang::tr("恢复默认", "Reset Defaults"), QDialogButtonBox::ResetRole);
    if (QPushButton *okB = bb->button(QDialogButtonBox::Ok)) {
        okB->setText(AppLang::tr("确定保存", "Save & Close"));
        okB->setProperty("accent", true);
    }
    if (QPushButton *cancelB = bb->button(QDialogButtonBox::Cancel)) {
        cancelB->setText(AppLang::tr("取消", "Cancel"));
    }
    QObject::connect(resetBtn, &QPushButton::clicked, dlg, [working, syncAllWidgetsFromWorking]() {
        *working = Pcb3DPreviewWidget::LightingSettings{};
        syncAllWidgetsFromWorking();
    });
    QObject::connect(bb, &QDialogButtonBox::accepted, dlg, [this, dlg, working, committed]() {
        *committed = true;
        if (m_pcb3dWidget) m_pcb3dWidget->setLightingSettings(*working);
        saveCurrent3DLightingSettings();
        dlg->accept();
    });
    QObject::connect(bb, &QDialogButtonBox::rejected, dlg, [dlg]() {
        dlg->reject();
    });
    QObject::connect(dlg, &QDialog::finished, this, [this, original, committed](int) {
        if (!*committed && m_pcb3dWidget) {
            m_pcb3dWidget->setLightingSettings(*original);
        }
    });
    root->addWidget(bb);

    dlg->adjustSize();
    if (m_noWheelFilter) {
        for (QSlider* s : dlg->findChildren<QSlider*>()) s->installEventFilter(m_noWheelFilter);
    }
    // 优先停靠在主窗口右侧参数区上方，完全让出左侧 3D 实时渲染区
    const QRect hostRect = frameGeometry();
    const int dlgW = dlg->sizeHint().width();
    const int dlgH = dlg->sizeHint().height();
    const int targetX = qMax(hostRect.left() + 24, hostRect.right() - dlgW - 18);
    const int targetY = hostRect.top() + qMax(48, (hostRect.height() - dlgH) / 2);
    dlg->move(targetX, targetY);
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

void MainWindow::showWelcomeDialog(bool forceShow) {
    QSettings settings;
    if (!forceShow) {
        if (qEnvironmentVariableIntValue("PCBLG_SKIP_WELCOME") == 1) return;
        if (!settings.value(QStringLiteral("ui/showWelcome"), true).toBool()) return;
    }

    QDialog dlg(this);
    dlg.setObjectName(QStringLiteral("welcomeDialog"));
    dlg.setWindowTitle(AppLang::tr("欢迎使用 %1", "Welcome to %1").arg(AppInfo::windowTitle()));
    dlg.setModal(true);
    dlg.setMinimumWidth(740);

    auto *mainLay = new QHBoxLayout(&dlg);
    mainLay->setSpacing(22);
    mainLay->setContentsMargins(22, 20, 22, 18);

    // 左侧：圆角 Logo + 醒目版本号徽章
    auto *leftLay = new QVBoxLayout;
    leftLay->setSpacing(10);
    leftLay->setAlignment(Qt::AlignTop | Qt::AlignHCenter);

    auto *logoLabel = new QLabel(&dlg);
    QPixmap logo(QStringLiteral(":/icons/logo_rounded.png"));
    if (!logo.isNull()) {
        logoLabel->setPixmap(logo.scaled(196, 196, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    logoLabel->setAlignment(Qt::AlignCenter);
    leftLay->addWidget(logoLabel);

    auto *verBadgeLeft = new QLabel(AppInfo::versionTag(), &dlg);
    verBadgeLeft->setObjectName(QStringLiteral("welcomeVersionBadge"));
    verBadgeLeft->setAlignment(Qt::AlignCenter);
    verBadgeLeft->setStyleSheet(QStringLiteral(
        "QLabel {"
        "  background-color: #25323B;"
        "  color: #60CDFF;"
        "  border: 1px solid #355063;"
        "  border-radius: 12px;"
        "  padding: 4px 16px;"
        "  font-size: 13px;"
        "  font-weight: bold;"
        "}"));
    leftLay->addWidget(verBadgeLeft, 0, Qt::AlignHCenter);

    auto *taglineLabel = new QLabel(AppLang::tr(
        "PCB 透光 / 双面艺术画\n设计与预览工具",
        "PCB Backlit & Double-Sided\nArtwork Design Tool"), &dlg);
    taglineLabel->setAlignment(Qt::AlignCenter);
    taglineLabel->setStyleSheet(QStringLiteral("QLabel { color: #A0A0A0; font-size: 12px; }"));
    leftLay->addWidget(taglineLabel);
    leftLay->addStretch();
    mainLay->addLayout(leftLay, 0);

    // 右侧：标题 + 醒目版本/交流群/项目地址信息卡片 + 快速上手 + 底部按钮
    auto *rightLay = new QVBoxLayout;
    rightLay->setSpacing(12);

    auto *headerLay = new QHBoxLayout;
    headerLay->setSpacing(10);
    auto *titleLabel = new QLabel(AppInfo::name(), &dlg);
    titleLabel->setStyleSheet(QStringLiteral("QLabel { font-size: 20px; font-weight: bold; color: #F3F3F3; }"));
    headerLay->addWidget(titleLabel);

    auto *verTagInline = new QLabel(AppInfo::versionTag(), &dlg);
    verTagInline->setStyleSheet(QStringLiteral(
        "QLabel {"
        "  background-color: #2A2A2A;"
        "  color: #60CDFF;"
        "  border: 1px solid #3E3E3E;"
        "  border-radius: 6px;"
        "  padding: 2px 9px;"
        "  font-size: 12px;"
        "  font-weight: bold;"
        "}"));
    headerLay->addWidget(verTagInline);
    headerLay->addStretch();
    rightLay->addLayout(headerLay);

    // 醒目的版本 / 官方 QQ 交流群 / GitHub 开源地址信息卡片（原生深色 Fluent 配色）
    auto *infoCard = new QFrame(&dlg);
    infoCard->setObjectName(QStringLiteral("welcomeInfoCard"));
    infoCard->setStyleSheet(QStringLiteral(
        "QFrame#welcomeInfoCard {"
        "  background-color: #232323;"
        "  border: 1px solid #3D3D3D;"
        "  border-radius: 8px;"
        "}"));
    auto *infoGrid = new QGridLayout(infoCard);
    infoGrid->setContentsMargins(14, 12, 14, 12);
    infoGrid->setHorizontalSpacing(14);
    infoGrid->setVerticalSpacing(9);
    infoGrid->setColumnStretch(1, 1);

    const QString keyStyle = QStringLiteral("QLabel { color: #A8A8A8; font-weight: bold; font-size: 12px; }");

    // 1. 当前版本
    auto *verKey = new QLabel(AppLang::tr("当前版本", "Version"), infoCard);
    verKey->setStyleSheet(keyStyle);
    auto *verVal = new QLabel(AppInfo::windowTitle(), infoCard);
    verVal->setTextInteractionFlags(Qt::TextSelectableByMouse);
    verVal->setStyleSheet(QStringLiteral("QLabel { color: #F3F3F3; font-weight: bold; font-size: 13px; }"));
    infoGrid->addWidget(verKey, 0, 0, Qt::AlignVCenter | Qt::AlignLeft);
    infoGrid->addWidget(verVal, 0, 1, Qt::AlignVCenter | Qt::AlignLeft);

    // 2. 官方交流 QQ 群
    auto *qqKey = new QLabel(AppLang::tr("官方 QQ 群", "QQ Group"), infoCard);
    qqKey->setStyleSheet(keyStyle);
    auto *qqRow = new QHBoxLayout;
    qqRow->setSpacing(8);
    auto *qqNumLabel = new QLabel(AppInfo::qqGroupNumber(), infoCard);
    qqNumLabel->setObjectName(QStringLiteral("welcomeQqGroupLabel"));
    qqNumLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    qqNumLabel->setStyleSheet(QStringLiteral("QLabel { color: #60CDFF; font-weight: bold; font-size: 15px; }"));
    qqRow->addWidget(qqNumLabel);

    auto *copyQqBtn = new QPushButton(AppLang::tr("复制群号", "Copy"), infoCard);
    copyQqBtn->setObjectName(QStringLiteral("welcomeCopyQqBtn"));
    copyQqBtn->setCursor(Qt::PointingHandCursor);
    QPointer<QPushButton> safeCopyBtn(copyQqBtn);
    connect(copyQqBtn, &QPushButton::clicked, &dlg, [safeCopyBtn]() {
        if (QClipboard *cb = QApplication::clipboard()) {
            cb->setText(AppInfo::qqGroupNumber());
        }
        if (safeCopyBtn) {
            safeCopyBtn->setText(AppLang::tr("已复制 ✓", "Copied ✓"));
            QTimer::singleShot(1800, safeCopyBtn.data(), [safeCopyBtn]() {
                if (safeCopyBtn) safeCopyBtn->setText(AppLang::tr("复制群号", "Copy"));
            });
        }
    });
    qqRow->addWidget(copyQqBtn);

    auto *joinQqBtn = new QPushButton(AppLang::tr("一键加群", "Join Group"), infoCard);
    joinQqBtn->setObjectName(QStringLiteral("welcomeJoinQqBtn"));
    joinQqBtn->setCursor(Qt::PointingHandCursor);
    connect(joinQqBtn, &QPushButton::clicked, &dlg, []() {
        QDesktopServices::openUrl(QUrl(AppInfo::qqGroupJoinUrl()));
    });
    qqRow->addWidget(joinQqBtn);
    qqRow->addStretch();
    infoGrid->addWidget(qqKey, 1, 0, Qt::AlignVCenter | Qt::AlignLeft);
    infoGrid->addLayout(qqRow, 1, 1);

    // 3. GitHub 开源地址
    auto *repoKey = new QLabel(AppLang::tr("项目地址", "GitHub Repo"), infoCard);
    repoKey->setStyleSheet(keyStyle);
    auto *repoLink = new QLabel(
        QStringLiteral("<a href='%1' style='color:#60CDFF; text-decoration:none;'>%1</a>")
            .arg(AppInfo::githubUrl()),
        infoCard);
    repoLink->setObjectName(QStringLiteral("welcomeGithubLink"));
    repoLink->setTextFormat(Qt::RichText);
    repoLink->setOpenExternalLinks(true);
    repoLink->setTextInteractionFlags(Qt::TextBrowserInteraction);
    repoLink->setStyleSheet(QStringLiteral("QLabel { font-size: 13px; }"));
    infoGrid->addWidget(repoKey, 2, 0, Qt::AlignVCenter | Qt::AlignLeft);
    infoGrid->addWidget(repoLink, 2, 1, Qt::AlignVCenter | Qt::AlignLeft);

    rightLay->addWidget(infoCard);

    // 快速上手与特性一览
    auto *guideLabel = new QLabel(AppLang::tr(
        "<b>快速上手：</b><br>"
        "① 点击「导入图纸」设置真实尺寸、圆角/钥匙链孔、DXF 板框或透明 PNG 自动抠边<br>"
        "② 切换 <b>3D / 2D 正背面预览</b>，按需展开参数分组精调金属、丝印与透光层<br>"
        "③ 导出分层生产图纸或 <b>.eprj3</b> 工程，一键接入嘉立创 EDA 3D 预览与打样<br><br>"
        "<b>核心特性：</b><br>"
        "• 透光艺术画 / 双面艺术画 · 普通丝印 / 彩色丝印（原图 + 沉金）<br>"
        "• 沉金 / 喷锡 / OSP 金属光泽与专业 3D 灯光材质调节<br>"
        "• 自动重心布灯、背面细灯条透光模拟、局部选区独立调参<br>"
        "• 画图实时编辑（文件 → 画图实时编辑，按 <b>Ctrl+S</b> 自动同步）<br>"
        "• 随时可在顶部「选项」中重开本欢迎页、交互式新手教程或调节界面缩放",
        "<b>Quick Start:</b><br>"
        "① Click 'Import Image' to crop with real mm dimensions, rounded corners/keychain hole, DXF outline, or transparent PNG auto-outline<br>"
        "② Switch between <b>3D / 2D Front & Back Preview</b> and fine-tune metal, silkscreen, and backlit layers<br>"
        "③ Export production layers or <b>.eprj3</b> for JLCEDA one-click 3D preview & PCB ordering<br><br>"
        "<b>Highlights:</b><br>"
        "• Backlit Art / Double-Sided Art · Normal / Color Silkscreen (Original + ENIG)<br>"
        "• ENIG / HASL / OSP metallic finish with customizable 3D lighting & materials<br>"
        "• Auto LED strip layout, backlit light simulation, and per-region local tuning<br>"
        "• Live Edit in Paint (File → Live Edit in Paint, press <b>Ctrl+S</b> to sync)<br>"
        "• Reopen this welcome dialog, interactive tutorials, or adjust UI scale anytime under Option"),
        &dlg);
    guideLabel->setTextFormat(Qt::RichText);
    guideLabel->setWordWrap(true);
    guideLabel->setStyleSheet(QStringLiteral("QLabel { color: #DCDCDC; line-height: 1.45; }"));
    rightLay->addWidget(guideLabel);
    rightLay->addStretch();

    // 底部：以后不再出现 + GitHub 按钮 + 开始使用
    auto *bottomLay = new QHBoxLayout;
    bottomLay->setSpacing(10);
    auto *dontShow = new QCheckBox(AppLang::tr("以后不再出现", "Don't show again"), &dlg);
    dontShow->setObjectName(QStringLiteral("welcomeDontShowCheck"));
    dontShow->setChecked(!settings.value(QStringLiteral("ui/showWelcome"), true).toBool());
    bottomLay->addWidget(dontShow);
    bottomLay->addStretch();

    auto *starBtn = new QPushButton(AppLang::tr("访问 GitHub ⭐", "Visit GitHub ⭐"), &dlg);
    connect(starBtn, &QPushButton::clicked, &dlg, []() {
        QDesktopServices::openUrl(QUrl(AppInfo::githubUrl()));
    });
    bottomLay->addWidget(starBtn);

    auto *okBtn = new QPushButton(AppLang::tr("开始使用", "Get Started"), &dlg);
    okBtn->setObjectName(QStringLiteral("welcomeOkBtn"));
    okBtn->setProperty("accent", true);
    okBtn->setDefault(true);
    okBtn->setMinimumWidth(110);
    bottomLay->addWidget(okBtn);
    rightLay->addLayout(bottomLay);

    mainLay->addLayout(rightLay, 1);

    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    dlg.adjustSize();
    dlg.exec();

    // 持久化"以后不再出现"状态，重置所有设置后会清除该键重新显示
    settings.setValue(QStringLiteral("ui/showWelcome"), !dontShow->isChecked());
    settings.sync();
}

void MainWindow::resetAllSettings() {
    const QMessageBox::StandardButton ret = QMessageBox::question(
        this,
        AppLang::tr("重置所有设置", "Reset All Settings"),
        AppLang::tr("将清除所有本地设置（界面缩放、语言、自定义色值、3D 灯光与材质、欢迎页与新手引导记录）并恢复默认值。\n\n确定继续吗？",
                    "This will clear all local settings (UI scale, language, custom colors, 3D lighting & materials, welcome dialog & tutorial history) and restore defaults.\n\nContinue?"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ret != QMessageBox::Yes) return;

    // 清空 QSettings 全部键（界面缩放 / 语言 / 自定义色值 / 新手引导记录）
    QSettings s;
    s.remove(QString());
    s.sync();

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
    if (m_tutorial) {
        m_tutorial->setCardScale(1.0, false);
    }
    m_compatMode = false;
    if (action_compatMode) {
        QSignalBlocker b(action_compatMode);
        action_compatMode->setChecked(false);
    }
    if (m_3dLightingDialog) {
        m_3dLightingDialog->close();
    }
    if (m_pcb3dWidget) {
        m_pcb3dWidget->setLightingSettings(Pcb3DPreviewWidget::LightingSettings{});
    }
    // 清空磁盘设置后，运行时副本也必须回到默认值，否则本次会话仍沿用旧状态。
    if (action_antialias) action_antialias->setChecked(false);
    m_previewSmooth = false;
    m_mcpEnabled = true;
    m_mcpPort = 18765;
    applyMcpState();
    applyRenderBackend(0);
    m_savedNormalFinishIndex = 0;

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
    if (!m_origin.isNull()) renderBothSidesIfSharedChanged();

    QMessageBox::information(this, AppLang::tr("重置完成", "Reset Complete"),
        AppLang::tr("所有本地设置已恢复默认，即将重新打开欢迎页与新手调参引导教程。",
                    "All local settings have been restored to defaults. The welcome dialog and interactive tuning guide will reopen now."));

    // 重置后先弹出欢迎页，关闭后再弹出新手引导（首次模式锁定为透光艺术画 + 普通丝印，关闭/跳过/完成后自动解锁）
    QTimer::singleShot(120, this, [this]() {
        if (!isVisible()) return;
        showWelcomeDialog(false);
        if (!isVisible()) return;
        if (qEnvironmentVariableIntValue("PCBLG_SKIP_TUTORIAL") != 1) {
            TutorialGuideController::setFirstRunCompleted(true);
            startTutorial(true, 0, true);
        }
    });
}

QString MainWindow::currentSurfaceFinishKey() const {
    if (isColorSilkMode()) return QStringLiteral("沉金 (金黄色)");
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
    } else if (slider == s_cornerRadius) {
        if (slider->value() == 0)
            text += AppLang::tr("（直角）", " (Sharp)");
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
    if (m_editCropAction) m_editCropAction->setText(AppLang::tr("调整裁剪 / 板框尺寸...", "Adjust Crop / Board Mask..."));
    if (action_exportLayers) action_exportLayers->setText(AppLang::tr("导出图纸", "Export Layers..."));
    if (action_exportEprj3) action_exportEprj3->setText(AppLang::tr("导出嘉立创EDA工程 (.eprj3)...", "Export JLCEDA Project (.eprj3)..."));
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
    if (action_compatMode) {
        action_compatMode->setText(AppLang::tr("提高兼容性", "Improve Compatibility"));
        action_compatMode->setToolTip(AppLang::tr(
            "开启后在丝印底下保留阻焊层（不再将丝印下方开窗直连基材），呈现效果不变，但会降低透光能力。",
            "Keeps solder mask beneath silkscreen instead of exposing bare substrate. Appearance stays identical, but translucency is reduced."));
    }
    if (m_colorAction) m_colorAction->setText(AppLang::tr("颜色设置...", "Color Settings..."));
    if (m_3dLightingAction) m_3dLightingAction->setText(AppLang::tr("3D 灯光与材质设置...", "3D Lighting & Material Settings..."));
    if (m_tutorialMenu) m_tutorialMenu->setTitle(AppLang::tr("新手调参引导教程", "Interactive Tuning Guides"));
    if (m_tutorialAction) m_tutorialAction->setText(AppLang::tr("基础透光艺术画新手教程...", "Basic Backlit Art Guide..."));
    if (m_tutorialColorDoubleAction) m_tutorialColorDoubleAction->setText(AppLang::tr("彩色双面艺术画新手教程...", "Color Double-Sided Art Guide..."));
    if (m_welcomeAction) m_welcomeAction->setText(AppLang::tr("欢迎页与关于 (版本 / 交流群)...", "Welcome & About (Version / Community)..."));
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

    if (m_btnPreview2D) m_btnPreview2D->setText(AppLang::tr("2D 预览", "2D Preview"));
    if (m_btnPreview3D) m_btnPreview3D->setText(AppLang::tr("3D 预览", "3D Preview"));
    if (m_btnSideFront) m_btnSideFront->setText(AppLang::tr("正面", "Front"));
    if (m_btnSideBack) m_btnSideBack->setText(AppLang::tr("背面", "Back"));
    if (m_btn3DReset) m_btn3DReset->setText(AppLang::tr("重置视角", "Reset View"));
    if (m_btn3DLighting) m_btn3DLighting->setText(AppLang::tr("3D 灯光/材质...", "3D Light/Mat..."));
    if (m_pcb3dWidget) m_pcb3dWidget->setEmptyText(AppLang::tr("请导入图片...", "Please import an image..."));
    if (m_btnEmptyImport) m_btnEmptyImport->setText(AppLang::tr("导入图片", "Import Image"));
    if (m_emptyImportHintLabel) {
        m_emptyImportHintLabel->setText(AppLang::tr(
            "点击导入图纸，或直接将图片 / .pcblg 工程拖入预览区\n支持真实尺寸裁剪、透明 PNG 自动抠边与 DXF 板框",
            "Click to import or drag an image / .pcblg project here\nSupports mm crop, transparent PNG auto-outline & DXF"));
        m_emptyImportHintLabel->updateGeometry();
        if (m_emptyPreviewPage) {
            if (QFrame *card = m_emptyPreviewPage->findChild<QFrame*>(QStringLiteral("previewEmptyCard"))) {
                card->updateGeometry();
            }
        }
    }
    updatePreviewHeaderUi();
    if (l_composite && m_origin.isNull()) {
        l_composite->setText(AppLang::tr("请导入图片...", "Please import an image..."));
    }
    if (m_ctrlTitleLabel) m_ctrlTitleLabel->setText(AppLang::tr("<b>核心参数控制</b>", "<b>Core Parameters</b>"));
    if (m_groupBasic) m_groupBasic->setTitle(AppLang::tr("基础参数：全局", "Basic Parameters: Global"));
    if (m_artModeLabel) m_artModeLabel->setText(AppLang::tr("艺术画类型:", "Art Type:"));
    setComboItems(combo_artMode,
        {AppLang::tr("透光艺术画", "Backlit Art"),
         AppLang::tr("双面艺术画", "Double-Sided Art")},
        {QStringLiteral("backlit"), QStringLiteral("double_sided")});
    if (m_btnReplaceBackImage) m_btnReplaceBackImage->setText(AppLang::tr("调整背面裁剪 / 换图...", "Adjust / Replace Back Image..."));
    if (m_btnEditCrop) m_btnEditCrop->setText(AppLang::tr("调整图片裁剪与板框尺寸...", "Adjust Image Crop & Board Mask..."));
    if (m_silkModeLabel) m_silkModeLabel->setText(AppLang::tr("丝印类型:", "Silkscreen Type:"));
    setComboItems(combo_silkMode,
        {AppLang::tr("普通丝印", "Normal Silkscreen"),
         AppLang::tr("彩色丝印（原图+沉金）", "Color Silkscreen (Original + ENIG)")},
        {QStringLiteral("normal"), QStringLiteral("color")});
    if (m_colorSilkEdgeHintLabel) {
        m_colorSilkEdgeHintLabel->setText(AppLang::tr(
            "彩色丝印模式：普通丝印描边/增强已禁用，仅“使用金属”勾线生效。",
            "Color Silkscreen: Silkscreen stroke/enhance is disabled; only 'Use Metal Outline' is active."));
    }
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

    if (m_groupEdgeSpeck) m_groupEdgeSpeck->setTitle(AppLang::tr("细碎描边的面积阈值", "Edge Stroke Speck Threshold"));
    if (check_edgeSpeckEnable) check_edgeSpeckEnable->setToolTip(AppLang::tr("展开启用后，在描边叠加到图层前自动过滤掉面积小于阈值的孤立碎点/短碎线，不影响正常丝印与底色细节。",
                                                                              "When enabled, removes isolated tiny edge dots/fragments smaller than this area before compositing onto layers."));
    if (s_edgeSpeckArea) s_edgeSpeckArea->setToolTip(AppLang::tr("仅针对边缘描边/金属勾线：连通面积小于该像素数的孤立碎描边会被直接清除（0 表示不过滤）。",
                                                                 "Applies only to edge/metal strokes: isolated stroke components smaller than this area (px) are removed (0 = off)."));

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
    if (m_groupBacklightAssembly) m_groupBacklightAssembly->setTitle(AppLang::tr("背光电路板与结构（双板铜柱）", "Backlight Driver PCB & Standoffs"));
    if (check_blShow3DDriver) check_blShow3DDriver->setText(AppLang::tr("3D 显示铜柱、驱动板与背面器件", "Show Standoffs, Driver PCB & Rear Parts in 3D"));
    if (check_blLinkRadius) check_blLinkRadius->setText(AppLang::tr("散射半径随铜柱高度物理联动", "Link Light Spread Radius to Standoff Height"));
    if (m_blStandoffSpecLabel) m_blStandoffSpecLabel->setText(AppLang::tr("固定铜柱规格:", "Brass Standoff Spec:"));
    setComboItems(combo_blStandoffSpec, {
        AppLang::tr("M2 铜柱（Ø2.2mm 孔 / Ø4.6mm 柱）", "M2 Standoff (Ø2.2mm hole / Ø4.6mm hex)"),
        AppLang::tr("M1.6 铜柱（Ø1.8mm 孔 / Ø3.6mm 柱）", "M1.6 Standoff (Ø1.8mm hole / Ø3.6mm hex)")
    });
    if (m_blStandoffCountLabel) m_blStandoffCountLabel->setText(AppLang::tr("铜柱数量:", "Standoff Count:"));
    setComboItems(combo_blStandoffCount, {
        AppLang::tr("4 颗（四角自动定位）", "4 pcs (4 corners)"),
        AppLang::tr("2 颗（对边自动定位）", "2 pcs (2 edges)")
    });
    if (m_blDriverMaskLabel) m_blDriverMaskLabel->setText(AppLang::tr("背光驱动板阻焊颜色:", "Driver PCB Solder Mask:"));
    setComboItems(combo_blDriverMaskColor, {
        AppLang::tr("蓝色", "Blue"),
        AppLang::tr("黑色", "Black"),
        AppLang::tr("红色", "Red"),
        AppLang::tr("绿色", "Green"),
        AppLang::tr("白色（推荐：高反光匀光）", "White (Recommended Reflective)"),
        AppLang::tr("黄色", "Yellow"),
        AppLang::tr("紫色", "Purple")
    });
    if (m_blLightSourceLabel) m_blLightSourceLabel->setText(AppLang::tr("背光光源类型:", "Backlight Source Type:"));
    setComboItems(combo_blLightSource, {
        AppLang::tr("多点贴片 LED（支持嘉立创 SMT）", "Multi-Point SMD LEDs (SMT Ready)"),
        AppLang::tr("市售固定规格灯丝（26 / 38 / 53mm）", "Fixed 3V LED Filaments (26 / 38 / 53mm)"),
        AppLang::tr("自由长度灯棒（兼容旧版）", "Free-Length Strips (Legacy)")
    });
    if (m_blSmdPkgLabel) m_blSmdPkgLabel->setText(AppLang::tr("贴片 LED 封装:", "SMD LED Package:"));
    setComboItems(combo_blSmdPackage, {
        AppLang::tr("0603 贴片（1.6×0.8mm · 15mA）", "0603 SMD (1.6×0.8mm · 15mA)"),
        AppLang::tr("0805 贴片（2.0×1.25mm · 20mA）", "0805 SMD (2.0×1.25mm · 20mA)"),
        AppLang::tr("2835 高亮（3.5×2.8mm · 60mA）", "2835 High-Bright (3.5×2.8mm · 60mA)")
    });
    if (check_blFil26) check_blFil26->setText(AppLang::tr("26mm (发光17·70mA)", "26mm (17mm·70mA)"));
    if (check_blFil38) check_blFil38->setText(AppLang::tr("38mm (发光30·90mA)", "38mm (30mm·90mA)"));
    if (check_blFil53) check_blFil53->setText(AppLang::tr("53mm (发光45·120mA)", "53mm (45mm·120mA)"));
    if (m_blFixedColorLabel) m_blFixedColorLabel->setText(AppLang::tr("灯珠/灯丝颜色策略:", "LED Color Strategy:"));
    setComboItems(combo_blFixedColor, {
        AppLang::tr("按原图透光区自动分色（6种现货色）", "Auto Match Artwork (6 Stock Colors)"),
        AppLang::tr("全板统一：暖光 2700K", "Uniform: Warm White 2700K"),
        AppLang::tr("全板统一：白光 6500K", "Uniform: Cool White 6500K"),
        AppLang::tr("全板统一：红光", "Uniform: Red"),
        AppLang::tr("全板统一：蓝光", "Uniform: Blue"),
        AppLang::tr("全板统一：粉光", "Uniform: Pink"),
        AppLang::tr("全板统一：绿光", "Uniform: Green")
    });
    if (m_lightManagedHintLabel) {
        m_lightManagedHintLabel->setText(AppLang::tr(
            "已启用「背光电路板与结构」：光源规格、数量与自动排布已由下方分组统一管理，此处仅控制显示叠加与光效参数。",
            "Driver PCB mode active: LED specs, count & auto-layout are managed in the Backlight Driver PCB section below."));
    }
    if (m_btnBlAutoLayout) m_btnBlAutoLayout->setText(AppLang::tr("自动排布背光光源", "Auto-Place Backlight LEDs"));
    if (m_btnBlSimulate) m_btnBlSimulate->setText(AppLang::tr("嘉立创 EDA 生成电路与 2D PCB 热仿真...", "JLCEDA Circuit & 2D PCB Thermal Sim..."));
    if (m_blPowerModeLabel) m_blPowerModeLabel->setText(AppLang::tr("供电方案:", "Power Supply:"));
    setComboItems(combo_blPowerMode, {
        AppLang::tr("USB Type-C 5V 直供电（双 5.1kΩ CC）", "USB Type-C 5V Direct (Dual 5.1kΩ CC)"),
        AppLang::tr("锂电池 3.7V 充放电 + Type-C 充电", "Li-Po 3.7V Charge/Discharge + Type-C")
    });
    if (m_blChargerIcLabel) m_blChargerIcLabel->setText(AppLang::tr("充电管理芯片:", "Charger IC:"));
    setComboItems(combo_blChargerIc, {
        AppLang::tr("TP4056 (SOP-8 · 1A 常用)", "TP4056 (SOP-8 · 1A)"),
        AppLang::tr("TP4057 (SOT23-6 · 500mA 超小)", "TP4057 (SOT23-6 · 500mA)"),
        AppLang::tr("LGS4056H (SOP-8 · 低压差)", "LGS4056H (SOP-8 · Low Dropout)")
    });
    if (m_blBatteryConnLabel) m_blBatteryConnLabel->setText(AppLang::tr("电池接口封装:", "Battery Connector:"));
    setComboItems(combo_blBatteryConn, {
        AppLang::tr("PH2.0 2P 卧贴座", "PH2.0 2P SMD Header"),
        AppLang::tr("MX1.25 2P 卧贴座（超小）", "MX1.25 2P Compact Header"),
        AppLang::tr("仅双焊盘（无座直焊最薄）", "Solder Pads Only (Slimmest)")
    });
    if (check_blBatProt) check_blBatProt->setText(AppLang::tr("板载锂电保护 (DW01A + 8205A)", "On-Board Protection (DW01A + 8205A)"));
    if (m_blControlModeLabel) m_blControlModeLabel->setText(AppLang::tr("触发与亮度控制:", "Switch & Dimming Control:"));
    setComboItems(combo_blControlMode, {
        AppLang::tr("无开关（通电常亮）", "Always On (No Switch)"),
        AppLang::tr("物理拨动开关（仅开关）", "Physical Slide Switch (On/Off)"),
        AppLang::tr("物理轻触按键（开关 + 调光）", "Tactile Button (On/Off + Dimming)"),
        AppLang::tr("电容触摸（仅开关）", "Capacitive Touch (On/Off)"),
        AppLang::tr("电容触摸（短按开关 + 长按无级调光）", "Capacitive Touch (On/Off + Stepless Dimming)")
    });
    if (m_blDimmerIcLabel) m_blDimmerIcLabel->setText(AppLang::tr("触摸 / 调光芯片:", "Touch / Dimmer IC:"));
    setComboItems(combo_blDimmerIc, {
        AppLang::tr("SGL8022W (SOP-8 · 触摸/按键无级调光)", "SGL8022W (SOP-8 · Stepless PWM)"),
        AppLang::tr("TTP223 (SOT23-6 · 经典触摸开关)", "TTP223 (SOT23-6 · Touch Switch)"),
        AppLang::tr("EC190708 (SOT23-6 · 按键无级调光)", "EC190708 (SOT23-6 · Button Dimmer)")
    });
    if (m_blPassivePkgLabel) m_blPassivePkgLabel->setText(AppLang::tr("阻容焊接封装:", "Resistor / Capacitor Package:"));
    setComboItems(combo_blPassivePkg, {
        AppLang::tr("0603 (0.1W · SMT 紧凑)", "0603 (0.1W · Compact SMT)"),
        AppLang::tr("0805 (0.125W · 手焊/SMT 均衡)", "0805 (0.125W · Balanced)"),
        AppLang::tr("1206 (0.25W · 推荐大电流灯丝)", "1206 (0.25W · High-Current Filaments)")
    });
    const QStringList edgeLabels = {
        AppLang::tr("底边 (Bottom)", "Bottom Edge"),
        AppLang::tr("右边 (Right)", "Right Edge"),
        AppLang::tr("左边 (Left)", "Left Edge"),
        AppLang::tr("顶边 (Top)", "Top Edge")
    };
    if (m_blUsbEdgeLabel) m_blUsbEdgeLabel->setText(AppLang::tr("USB Type-C 所在板边:", "USB Type-C Edge:"));
    setComboItems(combo_blUsbEdge, edgeLabels);
    if (m_blCtrlEdgeLabel) m_blCtrlEdgeLabel->setText(AppLang::tr("开关 / 触摸区所在板边:", "Switch / Touch Pad Edge:"));
    setComboItems(combo_blCtrlEdge, edgeLabels);
    if (m_blPanelizeLabel) m_blPanelizeLabel->setText(AppLang::tr("自动拼版策略:", "Panelization Mode:"));
    setComboItems(combo_blPanelize, {
        AppLang::tr("独立双工程（同尺寸同孔位 · 推荐免费券）", "Dual Independent Projects (Free Coupon Safe)"),
        AppLang::tr("单板邮票孔拼版（艺术板 + 灯板）", "Single Panel with Stamp Holes"),
        AppLang::tr("单板 V-Cut 拼版（艺术板 + 灯板）", "Single Panel with V-Cut")
    });
    refreshBacklightElectricalSummary();
    if (m_groupBoardShape) m_groupBoardShape->setTitle(AppLang::tr("板框外形（圆角 / 钥匙链孔）", "Board Shape (Corners / Keychain Hole)"));
    if (check_holeEnable) {
        check_holeEnable->setText(AppLang::tr("启用钥匙链贯通孔", "Enable Keychain Through-Hole"));
        check_holeEnable->setToolTip(AppLang::tr("在板上切出正反贯通的钥匙链孔，并在导出时额外生成标准 DXF 板框与开孔文件。",
                                                 "Cuts a through-hole aligned on front & back, and exports a standard DXF outline + hole file."));
    }
    if (m_holeShapeLabel) m_holeShapeLabel->setText(AppLang::tr("挂孔形态:", "Hole Shape:"));
    setComboItems(combo_holeShape, {
        AppLang::tr("圆形挂孔", "Round Hole"),
        AppLang::tr("居中长条圆角开槽（穿挂绳/条带）", "Rounded Lanyard Slot")
    });
    if (m_holePresetLabel) m_holePresetLabel->setText(AppLang::tr("开孔预设位置:", "Hole Position Preset:"));
    setComboItems(combo_holePreset, {
        AppLang::tr("顶部居中", "Top Center"),
        AppLang::tr("左上角", "Top Left"),
        AppLang::tr("右上角", "Top Right"),
        AppLang::tr("左侧居中", "Left Center"),
        AppLang::tr("右侧居中", "Right Center"),
        AppLang::tr("底部居中", "Bottom Center"),
        AppLang::tr("左下角", "Bottom Left"),
        AppLang::tr("右下角", "Bottom Right"),
        AppLang::tr("自定义", "Custom")
    });
    if (check_holeExternalTab) {
        check_holeExternalTab->setText(AppLang::tr("外置挂孔（外凸挂耳，不占画面）", "External Hanging Tab (Protruding, Preserves Artwork)"));
        check_holeExternalTab->setToolTip(AppLang::tr("勾选：在主板外缘向外长出一个一体成形的凸出挂耳用于打孔/开槽，不挖掉原图任何画面区域。",
                                                     "Checked: extends a solid protruding tab outward from the board edge for the hole/slot without cutting into your artwork."));
    }
    if (check_holeMetalRing) {
        check_holeMetalRing->setText(AppLang::tr("金属包边环（PTH 沉金/OSP/喷锡环）", "Metal Plated Ring (PTH ENIG/OSP/HASL)"));
        check_holeMetalRing->setToolTip(AppLang::tr("勾选：孔周围和孔壁带有金属包边环（PTH）；取消：无金属包边光孔（NPTH）。",
                                                    "Checked: metallic ring + plated hole wall (PTH); Unchecked: bare non-plated hole (NPTH)."));
    }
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
    if (btn_exportEprj3) {
        btn_exportEprj3->setText(AppLang::tr("导出 .eprj3 工程", "Export .eprj3 Project"));
        btn_exportEprj3->setToolTip(AppLang::tr("直接导出嘉立创 EDA 专业版文件夹化工程（.eprj3），包含圆角板框、贯通孔、矢量铜/阻焊/丝印及彩色丝印贴图。",
                                                 "Export a JLCEDA Pro folder project (.eprj3) with rounded outline, through-hole, vector copper/mask/silk, and color silkscreen."));
    }
    if (check_expandPreviews) check_expandPreviews->setText(AppLang::tr("展开生产层预览", "Show Layer Previews"));

    updateLayerPanelTitles();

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
    setTitles(s_edgeSpeckArea, "细碎描边面积 (像素)", "Min Edge Stroke Area (px)");
    setTitles(s_globalMeshPitch, "网孔间距 (像素)", "Dot Pitch (px)");
    setTitles(s_globalMeshAngle, "排列角度", "Grid Angle");
    setTitles(s_globalMeshJitter, "抖动灰度 (曝光 -100..+100)", "Exposure Bias (-100..+100)");
    setTitles(s_globalMeshGrayMin, "灰度下限 (%)", "Gray Min (%)");
    setTitles(s_globalMeshGrayMax, "灰度上限 (%)", "Gray Max (%)");
    setTitles(s_globalMeshVariation, "斑点起伏 (大小不均)", "Dot Variation");
    setTitles(s_autoSense, "自动布灯数量(0不开)", "Auto LED Count (0=Off)");
    setTitles(s_blLedCount, "目标光源数量", "Target LED Count");
    setTitles(s_ledRad, "灯光散射半径", "LED Scatter Radius");
    setTitles(s_ledIntensity, "灯光中心不透明度", "LED Center Opacity");
    setTitles(s_blStandoffHeight, "铜柱高度 (mm)", "Standoff Height (mm)");
    setTitles(s_blUsbPos, "USB 接口沿边位置 (%)", "USB Edge Position (%)");
    setTitles(s_blCtrlPos, "开关/触摸沿边位置 (%)", "Switch/Touch Position (%)");
    setTitles(s_bareSubstrateGrayA, "灰度下限A (%)", "Gray Min A (%)");
    setTitles(s_bareSubstrateGrayB, "灰度上限B (%)", "Gray Max B (%)");
    setTitles(s_bareSubstrateColorSimilarity, "颜色相似度C (%)", "Color Similarity C (%)");
    setTitles(s_edgeThresh, "强边缘阈值/边缘下限阈值", "Strong Edge / Min Threshold");
    setTitles(s_edgeThreshMax, "弱边缘阈值/边缘上限阈值", "Weak Edge / Max Threshold");
    setTitles(s_edgeWidth, "金属勾线线宽 (像素)", "Metal Outline Width (px)");
    setTitles(s_autoInvert, "自动反色范围", "Auto Invert Range");
    setTitles(s_edgeSmooth, "曲线边缘 (平滑半径 像素)", "Curved Edge Smooth Radius (px)");
    setTitles(s_cornerRadius, "板框圆角半径 (%)", "Board Corner Radius (%)");
    if (s_cornerRadius) s_cornerRadius->setToolTip(AppLang::tr("按短边百分比设置四角圆角半径：0=直角，50=最大圆角/圆形；导出时同步生成标准 DXF 边框。",
                                                               "Corner radius as % of short edge (0=sharp, 50=pill/circle); exports matching vector DXF outline."));
    setTitles(s_holePosX, "孔位 X (%)", "Hole Position X (%)");
    setTitles(s_holePosY, "孔位 Y (%)", "Hole Position Y (%)");
    const bool isSlotShape = combo_holeShape && combo_holeShape->currentIndex() == BoardShapeConfig::Slot;
    setTitles(s_holeDiameter,
              isSlotShape ? "开槽宽度 (% 短边)" : "孔径 (% 短边)",
              isSlotShape ? "Slot Width (% Short Edge)" : "Hole Diameter (% Short Edge)");
    setTitles(s_holeSlotLength, "开槽长度 (% 短边)", "Slot Length (% Short Edge)");
    setTitles(s_holeRingWidth, "金属包边环宽 (%)", "Metal Ring Width (%)");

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

    updateModeUIState();
    refreshRegionUI();
    updateControlWidth();
    if (m_tutorial && m_tutorial->isActive()) {
        m_tutorial->refreshTexts();
    }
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
    });
    connect(s, &QSlider::sliderReleased, this, [this, s]() {
        endRegionSlider(s);
    });
    return s;
}

int MainWindow::activeSideIndex() const {
    return (m_artMode == ArtMode::DoubleSided && m_previewSide == BoardSide::Back) ? 1 : 0;
}

bool MainWindow::isColorSilkMode() const {
    return m_silkMode == SilkMode::Color;
}

bool MainWindow::isDoubleSidedMode() const {
    return m_artMode == ArtMode::DoubleSided;
}

bool MainWindow::isViewing2DBacklitBack() const {
    return m_previewMode == PreviewMode::Mode2D
        && m_artMode == ArtMode::Backlit
        && m_previewSide == BoardSide::Back;
}

QImage MainWindow::current2DDisplayComposite() const {
    if (isViewing2DBacklitBack() && !m_backlitBackPreview.isNull()) {
        return m_backlitBackPreview;
    }
    return m_previewComposite;
}

MainWindow::SideControlState MainWindow::readSideControlsFromUI() const {
    SideControlState st;
    if (s_gold) st.goldThresh = s_gold->value();
    if (s_silk) st.silkThresh = s_silk->value();
    if (s_trans) st.transThresh = s_trans->value();
    if (s_copperDepth) st.copperDepth = s_copperDepth->value();
    if (check_speckEnable) st.speckEnable = check_speckEnable->isChecked();
    if (s_speckArea) st.speckMinArea = s_speckArea->value();
    if (check_edgeSpeckEnable) st.edgeSpeckEnable = check_edgeSpeckEnable->isChecked();
    if (s_edgeSpeckArea) st.edgeSpeckMinArea = s_edgeSpeckArea->value();
    if (check_edgeSmooth) st.edgeSmoothEnable = check_edgeSmooth->isChecked();
    if (s_edgeSmooth) st.edgeSmoothRadius = s_edgeSmooth->value();
    if (check_globalMesh) st.globalMeshEnable = check_globalMesh->isChecked();
    if (combo_globalMeshShape) st.globalMeshShape = combo_globalMeshShape->currentIndex();
    if (combo_globalMeshArrangement) st.globalMeshArrangement = combo_globalMeshArrangement->currentIndex();
    if (s_globalMeshPitch) st.globalMeshPitch = s_globalMeshPitch->value();
    if (s_globalMeshAngle) st.globalMeshAngle = s_globalMeshAngle->value();
    if (s_globalMeshJitter) st.globalMeshJitter = s_globalMeshJitter->value();
    if (combo_globalMeshPolarity) st.globalMeshPolarity = combo_globalMeshPolarity->currentIndex();
    if (s_globalMeshVariation) st.globalMeshVariation = s_globalMeshVariation->value();
    if (s_globalMeshGrayMin) st.globalMeshGrayMin = s_globalMeshGrayMin->value();
    if (s_globalMeshGrayMax) st.globalMeshGrayMax = s_globalMeshGrayMax->value();
    if (check_bareSubstrateEnable) st.bareSubstrateEnable = check_bareSubstrateEnable->isChecked();
    if (radio_bareSubstrateGray) st.bareSubstrateGrayMode = radio_bareSubstrateGray->isChecked();
    if (s_bareSubstrateGrayA) st.bareSubstrateGrayA = s_bareSubstrateGrayA->value();
    if (s_bareSubstrateGrayB) st.bareSubstrateGrayB = s_bareSubstrateGrayB->value();
    if (s_bareSubstrateColorSimilarity) st.bareSubstrateColorSimilarity = s_bareSubstrateColorSimilarity->value();
    if (check_edgeEnable) st.edgeEnable = check_edgeEnable->isChecked();
    if (radio_edgeStroke) st.edgeStroke = radio_edgeStroke->isChecked();
    if (s_edgeThresh) st.edgeThreshMin = s_edgeThresh->value();
    if (s_edgeThreshMax) st.edgeThreshMax = s_edgeThreshMax->value();
    if (s_autoInvert) st.autoInvert = s_autoInvert->value();
    if (check_useMetalEdge) st.useMetalEdge = check_useMetalEdge->isChecked();
    if (check_exposeMetalEdge) st.exposeMetalEdge = check_exposeMetalEdge->isChecked();
    if (s_edgeWidth) st.edgeWidth = s_edgeWidth->value();
    return st;
}

void MainWindow::applySideControlsToUI(const SideControlState& st) {
    auto setSlider = [this](QSlider* s, int value) {
        if (!s) return;
        const int clamped = qBound(s->minimum(), value, s->maximum());
        QSignalBlocker blocker(s);
        s->setValue(clamped);
        updateSliderLabelText(s);
    };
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
        QSignalBlocker blocker(c);
        c->setCurrentIndex(qBound(0, index, qMax(0, c->count() - 1)));
    };

    const bool prevApplying = m_isApplyingArgs;
    m_isApplyingArgs = true;

    setSlider(s_gold, st.goldThresh);
    setSlider(s_silk, st.silkThresh);
    setSlider(s_trans, st.transThresh);
    setSlider(s_copperDepth, st.copperDepth);

    setCheck(check_bareSubstrateEnable, st.bareSubstrateEnable);
    setRadio(radio_bareSubstrateGray, st.bareSubstrateGrayMode);
    setRadio(radio_bareSubstrateColor, !st.bareSubstrateGrayMode);
    setSlider(s_bareSubstrateGrayA, st.bareSubstrateGrayA);
    setSlider(s_bareSubstrateGrayB, st.bareSubstrateGrayB);
    setSlider(s_bareSubstrateColorSimilarity, st.bareSubstrateColorSimilarity);

    setCheck(check_speckEnable, st.speckEnable);
    setSlider(s_speckArea, st.speckMinArea);
    if (s_speckArea && check_speckEnable) s_speckArea->setEnabled(check_speckEnable->isChecked());

    setCheck(check_edgeSpeckEnable, st.edgeSpeckEnable);
    setSlider(s_edgeSpeckArea, st.edgeSpeckMinArea);
    if (s_edgeSpeckArea && check_edgeSpeckEnable) s_edgeSpeckArea->setEnabled(check_edgeSpeckEnable->isChecked());

    setSlider(s_edgeSmooth, st.edgeSmoothRadius);
    setCheck(check_edgeSmooth, st.edgeSmoothEnable);

    setCheck(check_globalMesh, st.globalMeshEnable);
    setCombo(combo_globalMeshShape, st.globalMeshShape);
    setCombo(combo_globalMeshArrangement, st.globalMeshArrangement);
    setSlider(s_globalMeshPitch, st.globalMeshPitch);
    setSlider(s_globalMeshAngle, st.globalMeshAngle);
    setSlider(s_globalMeshJitter, st.globalMeshJitter);
    setCombo(combo_globalMeshPolarity, st.globalMeshPolarity);
    setSlider(s_globalMeshVariation, st.globalMeshVariation);
    setSlider(s_globalMeshGrayMin, st.globalMeshGrayMin);
    setSlider(s_globalMeshGrayMax, st.globalMeshGrayMax);

    setCheck(check_edgeEnable, st.edgeEnable);
    setRadio(radio_edgeStroke, st.edgeStroke);
    setRadio(radio_edgeEnhance, !st.edgeStroke);
    setSlider(s_edgeThresh, st.edgeThreshMin);
    setSlider(s_edgeThreshMax, st.edgeThreshMax);
    setSlider(s_autoInvert, st.autoInvert);
    setCheck(check_useMetalEdge, st.useMetalEdge);
    setCheck(check_exposeMetalEdge, st.exposeMetalEdge);
    setSlider(s_edgeWidth, st.edgeWidth);

    m_knownGlobals = globalRegionParameters();
    m_isApplyingArgs = prevApplying;
    updateModeUIState();
}

QJsonObject MainWindow::sideControlsToJson(const SideControlState& st) const {
    QJsonObject controls;
    controls["goldThresh"] = st.goldThresh;
    controls["silkThresh"] = st.silkThresh;
    controls["transThresh"] = st.transThresh;
    controls["copperDepth"] = st.copperDepth;
    controls["speckEnable"] = st.speckEnable;
    controls["speckMinArea"] = st.speckMinArea;
    controls["edgeSpeckEnable"] = st.edgeSpeckEnable;
    controls["edgeSpeckMinArea"] = st.edgeSpeckMinArea;
    controls["edgeSmoothEnable"] = st.edgeSmoothEnable;
    controls["edgeSmoothRadius"] = st.edgeSmoothRadius;
    controls["globalMeshEnable"] = st.globalMeshEnable;
    controls["globalMeshShape"] = st.globalMeshShape;
    controls["globalMeshArrangement"] = st.globalMeshArrangement;
    controls["globalMeshPitch"] = st.globalMeshPitch;
    controls["globalMeshAngle"] = st.globalMeshAngle;
    controls["globalMeshJitter"] = st.globalMeshJitter;
    controls["globalMeshPolarity"] = st.globalMeshPolarity;
    controls["globalMeshVariation"] = st.globalMeshVariation;
    controls["globalMeshGrayMin"] = st.globalMeshGrayMin;
    controls["globalMeshGrayMax"] = st.globalMeshGrayMax;
    controls["bareSubstrateEnable"] = st.bareSubstrateEnable;
    controls["bareSubstrateGrayMode"] = st.bareSubstrateGrayMode;
    controls["bareSubstrateGrayA"] = st.bareSubstrateGrayA;
    controls["bareSubstrateGrayB"] = st.bareSubstrateGrayB;
    controls["bareSubstrateColorSimilarity"] = st.bareSubstrateColorSimilarity;
    controls["edgeEnable"] = st.edgeEnable;
    controls["edgeMode"] = st.edgeStroke ? QStringLiteral("stroke") : QStringLiteral("enhance");
    controls["edgeThreshMin"] = st.edgeThreshMin;
    controls["edgeThreshMax"] = st.edgeThreshMax;
    controls["autoInvert"] = st.autoInvert;
    controls["useMetalEdge"] = st.useMetalEdge;
    controls["exposeMetalEdge"] = st.exposeMetalEdge;
    controls["edgeWidth"] = st.edgeWidth;
    return controls;
}

MainWindow::SideControlState MainWindow::sideControlsFromJson(const QJsonObject& controls, const SideControlState& fallback) const {
    SideControlState st = fallback;
    st.goldThresh = controls.value("goldThresh").toInt(st.goldThresh);
    st.silkThresh = controls.value("silkThresh").toInt(st.silkThresh);
    st.transThresh = controls.value("transThresh").toInt(st.transThresh);
    st.copperDepth = controls.value("copperDepth").toInt(st.copperDepth);
    st.speckEnable = controls.value("speckEnable").toBool(st.speckEnable);
    st.speckMinArea = controls.value("speckMinArea").toInt(st.speckMinArea);
    st.edgeSpeckEnable = controls.value("edgeSpeckEnable").toBool(st.edgeSpeckEnable);
    st.edgeSpeckMinArea = controls.value("edgeSpeckMinArea").toInt(st.edgeSpeckMinArea);
    const bool legacySmooth = !controls.contains("edgeSmoothEnable") && controls.contains("edgeSmoothRadius")
        && controls.value("edgeSmoothRadius").toInt() > 0;
    const int savedSmooth = controls.value("edgeSmoothRadius").toInt(st.edgeSmoothRadius);
    st.edgeSmoothRadius = (savedSmooth > 0 || controls.contains("edgeSmoothEnable")) ? savedSmooth : 8;
    st.edgeSmoothEnable = controls.value("edgeSmoothEnable").toBool(legacySmooth);
    st.globalMeshEnable = controls.value("globalMeshEnable").toBool(st.globalMeshEnable);
    st.globalMeshShape = qBound(0, controls.value("globalMeshShape").toInt(st.globalMeshShape), 3);
    st.globalMeshArrangement = qBound(0, controls.value("globalMeshArrangement").toInt(st.globalMeshArrangement), 3);
    st.globalMeshPitch = controls.value("globalMeshPitch").toInt(st.globalMeshPitch);
    st.globalMeshAngle = controls.value("globalMeshAngle").toInt(st.globalMeshAngle);
    st.globalMeshJitter = controls.value("globalMeshJitter").toInt(st.globalMeshJitter);
    st.globalMeshPolarity = qBound(0, controls.value("globalMeshPolarity").toInt(st.globalMeshPolarity), 1);
    st.globalMeshVariation = controls.value("globalMeshVariation").toInt(st.globalMeshVariation);
    st.globalMeshGrayMin = controls.value("globalMeshGrayMin").toInt(st.globalMeshGrayMin);
    st.globalMeshGrayMax = controls.value("globalMeshGrayMax").toInt(st.globalMeshGrayMax);
    st.bareSubstrateEnable = controls.value("bareSubstrateEnable").toBool(st.bareSubstrateEnable);
    st.bareSubstrateGrayMode = controls.value("bareSubstrateGrayMode").toBool(st.bareSubstrateGrayMode);
    st.bareSubstrateGrayA = controls.value("bareSubstrateGrayA").toInt(st.bareSubstrateGrayA);
    st.bareSubstrateGrayB = controls.value("bareSubstrateGrayB").toInt(st.bareSubstrateGrayB);
    st.bareSubstrateColorSimilarity = controls.value("bareSubstrateColorSimilarity").toInt(st.bareSubstrateColorSimilarity);
    st.edgeEnable = legacySmooth || controls.value("edgeEnable").toBool(st.edgeEnable);
    if (controls.contains("edgeMode")) {
        st.edgeStroke = (controls.value("edgeMode").toString(QStringLiteral("stroke")) == QStringLiteral("stroke"));
    }
    st.edgeThreshMin = controls.value("edgeThreshMin").toInt(st.edgeThreshMin);
    st.edgeThreshMax = controls.value("edgeThreshMax").toInt(st.edgeThreshMax);
    st.autoInvert = controls.value("autoInvert").toInt(st.autoInvert);
    st.useMetalEdge = controls.value("useMetalEdge").toBool(st.useMetalEdge);
    st.exposeMetalEdge = controls.value("exposeMetalEdge").toBool(st.exposeMetalEdge);
    st.edgeWidth = controls.value("edgeWidth").toInt(st.edgeWidth);
    return st;
}

void MainWindow::saveActiveSideFromUI() {
    SideDocument& side = m_sides[activeSideIndex()];
    side.origin = m_origin;
    side.tempImagePath = m_tempImagePath;
    side.tempImageMTimeMs = m_tempImageMTimeMs;
    side.tempImageSize = m_tempImageSize;
    side.controls = readSideControlsFromUI();
    side.regions = m_regions;
    side.previewZoom = m_previewZoom;
    side.previewPan = m_previewPan;
    side.previewComposite = m_previewComposite;
    side.previewLayers = m_previewLayers;
    side.exportLayers = m_layers;
    side.fullResolutionGeneration = m_fullResolutionGeneration;
    side.enigPixels = m_enigPixels;
    side.enigTotalPixels = m_enigTotalPixels;
    side.enigAuthoritative = m_enigAuthoritative;
}

void MainWindow::loadActiveSideToUI() {
    const SideDocument& side = m_sides[activeSideIndex()];
    m_origin = side.origin;
    updatePreviewEmptyState();
    processedOrigin = m_origin;
    m_cachedRenderOrigin = QImage();
    m_cachedRenderOriginSourceKey = 0;
    m_tempImagePath = side.tempImagePath;
    m_tempImageMTimeMs = side.tempImageMTimeMs;
    m_tempImageSize = side.tempImageSize;
    m_regions = side.regions;
    m_regions.invalidateMasks();
    m_previewZoom = side.previewZoom;
    m_previewPan = side.previewPan;
    m_previewComposite = side.previewComposite;
    m_previewLayers = side.previewLayers;
    m_layers = side.exportLayers;
    m_fullResolutionGeneration = side.fullResolutionGeneration;
    m_enigPixels = side.enigPixels;
    m_enigTotalPixels = side.enigTotalPixels;
    m_enigAuthoritative = side.enigAuthoritative;

    applySideControlsToUI(side.controls);

    if (m_enigRatioLabel) {
        if (m_enigTotalPixels > 0) {
            const double ratio = 100.0 * double(m_enigPixels) / double(m_enigTotalPixels);
            m_enigRatioLabel->setText(AppLang::tr("沉金比例为：%1%", "ENIG Ratio: %1%").arg(ratio, 0, 'f', 2));
        } else {
            m_enigRatioLabel->setText(AppLang::tr("沉金比例为：--", "ENIG Ratio: --"));
        }
    }
}

void MainWindow::updateLayerPanelTitles() {
    const bool doubleSided = isDoubleSidedMode();
    const bool editingBack = doubleSided && (m_previewSide == BoardSide::Back);
    const bool colorSilk = isColorSilkMode();

    if (editingBack) {
        m_layerPreviewKeys[l_copper] = QStringLiteral("Bottom_Copper");
        m_layerPreviewKeys[l_mask] = QStringLiteral("Bottom_Mask");
        m_layerPreviewKeys[l_silk] = QStringLiteral("Bottom_Silk");
        m_layerPreviewKeys[l_bottom] = QStringLiteral("Bottom_Mask");
        if (m_layerTitleLabels[0]) m_layerTitleLabels[0]->setText(AppLang::tr("Bottom Copper (底层线路)", "Bottom Copper"));
        if (m_layerTitleLabels[1]) m_layerTitleLabels[1]->setText(AppLang::tr("Bottom Mask (底层阻焊)", "Bottom Mask"));
        if (m_layerTitleLabels[2]) {
            m_layerTitleLabels[2]->setText(colorSilk
                ? AppLang::tr("Bottom Silk (底层彩色丝印)", "Bottom Silk (Color)")
                : AppLang::tr("Bottom Silk (底层丝印)", "Bottom Silk"));
        }
        if (m_layerTitleLabels[3]) m_layerTitleLabels[3]->setText(AppLang::tr("Bottom Mask (透光)", "Bottom Mask"));
    } else {
        m_layerPreviewKeys[l_copper] = QStringLiteral("Top_Copper");
        m_layerPreviewKeys[l_mask] = QStringLiteral("Top_Mask");
        m_layerPreviewKeys[l_silk] = QStringLiteral("Top_Silk");
        m_layerPreviewKeys[l_bottom] = QStringLiteral("Bottom_Mask");
        if (m_layerTitleLabels[0]) m_layerTitleLabels[0]->setText(AppLang::tr("Top Copper (线路)", "Top Copper"));
        if (m_layerTitleLabels[1]) m_layerTitleLabels[1]->setText(AppLang::tr("Top Mask (阻焊)", "Top Mask"));
        if (m_layerTitleLabels[2]) {
            m_layerTitleLabels[2]->setText(colorSilk
                ? AppLang::tr("Top Silk (彩色丝印)", "Top Silk (Color)")
                : AppLang::tr("Top Silk (丝印)", "Top Silk"));
        }
        if (m_layerTitleLabels[3]) m_layerTitleLabels[3]->setText(AppLang::tr("Bottom Mask (透光)", "Bottom Mask"));
    }

    if (m_layerTitleLabels[3]) m_layerTitleLabels[3]->setVisible(!doubleSided);
    if (l_bottom) l_bottom->setVisible(!doubleSided);
}

void MainWindow::updatePreviewHeaderUi() {
    if (m_btnPreview2D) { QSignalBlocker b(m_btnPreview2D); m_btnPreview2D->setChecked(m_previewMode == PreviewMode::Mode2D); }
    if (m_btnPreview3D) { QSignalBlocker b(m_btnPreview3D); m_btnPreview3D->setChecked(m_previewMode == PreviewMode::Mode3D); }
    if (m_btnSideFront) { QSignalBlocker b(m_btnSideFront); m_btnSideFront->setChecked(m_previewSide == BoardSide::Front); }
    if (m_btnSideBack)  { QSignalBlocker b(m_btnSideBack);  m_btnSideBack->setChecked(m_previewSide == BoardSide::Back); }
    if (m_btn3DReset)    m_btn3DReset->setVisible(m_previewMode == PreviewMode::Mode3D);
    if (m_btn3DLighting) m_btn3DLighting->setVisible(m_previewMode == PreviewMode::Mode3D);

    if (m_activeSideBadgeLabel) {
        const QString artStr = isDoubleSidedMode()
            ? AppLang::tr("双面艺术画", "Double-Sided")
            : AppLang::tr("透光艺术画", "Backlit");
        const QString silkStr = isColorSilkMode()
            ? AppLang::tr("彩色丝印", "Color Silk")
            : AppLang::tr("普通丝印", "Normal Silk");
        const QString sideStr = (m_previewSide == BoardSide::Back)
            ? AppLang::tr("背面", "Back")
            : AppLang::tr("正面", "Front");
        m_activeSideBadgeLabel->setText(QStringLiteral("%1 · %2 · %3").arg(artStr, silkStr, sideStr));
    }

    if (m_previewHintLabel) {
        if (m_previewMode == PreviewMode::Mode3D) {
            m_previewHintLabel->setText(AppLang::tr(
                "<b>【3D 预览】左键旋转板体，右键/中键平移，滚轮缩放（可放大查看 35μm 铜厚微起伏），Shift+左键调光源，双击重置</b>",
                "<b>[3D Preview] Left drag: orbit, Right/Middle drag: pan, Wheel: zoom (macro zoom for 35um copper relief), Shift+Left: light, Double-click: reset</b>"));
        } else if (isDoubleSidedMode()) {
            m_previewHintLabel->setText(m_previewSide == BoardSide::Back
                ? AppLang::tr("<b>【2D 背面编辑】滚轮缩放，中键/右键平移；当前参数与选区独立作用于背面</b>",
                              "<b>[2D Back Edit] Wheel: zoom, Middle/Right drag: pan; parameters & regions apply independently to Back</b>")
                : AppLang::tr("<b>【2D 正面编辑】滚轮缩放，中键/右键平移；当前参数与选区独立作用于正面</b>",
                              "<b>[2D Front Edit] Wheel: zoom, Middle/Right drag: pan; parameters & regions apply independently to Front</b>"));
        } else if (m_previewSide == BoardSide::Back) {
            m_previewHintLabel->setText(AppLang::tr(
                "<b>【2D 背面预览】滚轮缩放，中键/右键平移（显示透光板背面阻焊开窗与灯条；切回正面可布灯与编辑选区）</b>",
                "<b>[2D Back Preview] Wheel: zoom, Middle/Right drag: pan (shows backlit bottom mask openings & LEDs; switch to Front to edit)</b>"));
        } else {
            m_previewHintLabel->setText(AppLang::tr(
                "<b>【预览区】滚轮缩放，中键/右键平移；区域编辑关闭时左键布灯</b>",
                "<b>[Preview] Wheel: zoom, Middle/Right drag: pan, Left click (regions off): place LED</b>"));
        }
    }
}

void MainWindow::updateModeUIState() {
    const bool colorSilk = isColorSilkMode();
    const bool doubleSided = isDoubleSidedMode();
    const bool starterLocked = isTutorialBasicModeLocked();

    if (combo_artMode) {
        QSignalBlocker b(combo_artMode);
        combo_artMode->setCurrentIndex(doubleSided ? 1 : 0);
        combo_artMode->setEnabled(!starterLocked);
        combo_artMode->setToolTip(starterLocked
            ? AppLang::tr("首次新手教程期间已锁定「透光艺术画」，完成或跳过教程后解锁",
                          "Locked to Backlit Art during first-run tutorial; unlocks when finished or skipped")
            : QString());
    }
    if (combo_silkMode) {
        QSignalBlocker b(combo_silkMode);
        combo_silkMode->setCurrentIndex(colorSilk ? 1 : 0);
        combo_silkMode->setEnabled(!starterLocked);
        combo_silkMode->setToolTip(starterLocked
            ? AppLang::tr("首次新手教程期间已锁定「普通丝印」，完成或跳过教程后解锁",
                          "Locked to Normal Silkscreen during first-run tutorial; unlocks when finished or skipped")
            : QString());
    }
    if (m_btnReplaceBackImage) {
        m_btnReplaceBackImage->setVisible(doubleSided);
    }

    // 彩色丝印：锁定沉金工艺，禁用全部丝印相关控件
    if (combo_surfaceFinish) {
        if (colorSilk) {
            QSignalBlocker b(combo_surfaceFinish);
            combo_surfaceFinish->setCurrentIndex(0); // 沉金 (金黄色)
            combo_surfaceFinish->setEnabled(false);
            combo_surfaceFinish->setToolTip(AppLang::tr("彩色丝印模式已锁定沉金工艺", "ENIG surface finish is locked in Color Silkscreen mode"));
        } else {
            combo_surfaceFinish->setEnabled(true);
            combo_surfaceFinish->setToolTip(QString());
        }
    }
    if (m_enigRatioLabel) {
        m_enigRatioLabel->setVisible(currentSurfaceFinishKey().contains(QStringLiteral("沉金")));
    }

    if (s_silk) {
        s_silk->setEnabled(!colorSilk);
        if (QLabel* lbl = s_silk->property("valueLabel").value<QLabel*>()) {
            lbl->setEnabled(!colorSilk);
        }
    }

    if (m_groupGlobalMesh) {
        m_groupGlobalMesh->setEnabled(!colorSilk);
        QWidget *meshContent = m_collapsibleGroups.value(m_groupGlobalMesh, nullptr);
        if (colorSilk) {
            m_groupGlobalMesh->setToolTip(AppLang::tr("彩色丝印模式下网孔灰度丝印已禁用", "Halftone silkscreen is disabled in Color Silkscreen mode"));
            if (meshContent && !meshContent->isHidden()) {
                meshContent->setMaximumHeight(0);
                meshContent->hide();
            }
        } else {
            m_groupGlobalMesh->setToolTip(QString());
            if (meshContent && check_globalMesh && check_globalMesh->isChecked() && meshContent->isHidden()) {
                meshContent->setMaximumHeight(QWIDGETSIZE_MAX);
                meshContent->show();
            }
        }
    }

    if (m_groupBareSubstrate) {
        m_groupBareSubstrate->setEnabled(true);
        m_groupBareSubstrate->setToolTip(colorSilk
            ? AppLang::tr("彩色丝印模式下通常不建议大面积裸露基材；如特殊工艺需要露出 FR-4 基材，展开即可启用并在 2D/3D 与导出中生效。",
                          "Bare FR-4 is usually uncommon with Color Silkscreen, but remains fully available here for special designs (renders in 2D/3D and exports transparent silkscreen).")
            : QString());
    }

    if (m_colorSilkEdgeHintLabel) {
        m_colorSilkEdgeHintLabel->setVisible(colorSilk);
    }
    if (s_autoInvert) {
        const bool useMetal = check_useMetalEdge && check_useMetalEdge->isChecked();
        s_autoInvert->setEnabled(!colorSilk && !useMetal);
        if (QLabel* lbl = s_autoInvert->property("valueLabel").value<QLabel*>()) {
            lbl->setEnabled(!colorSilk && !useMetal);
        }
    }

    // 双面艺术画：禁用并隐藏透光阈值与灯光分组
    if (s_trans) {
        s_trans->setVisible(!doubleSided);
        s_trans->setEnabled(!doubleSided);
        if (QLabel* lbl = s_trans->property("valueLabel").value<QLabel*>()) {
            lbl->setVisible(!doubleSided);
            lbl->setEnabled(!doubleSided);
        }
    }
    if (m_groupLight) {
        m_groupLight->setVisible(!doubleSided);
        if (doubleSided) {
            m_isPlacing = false;
        }
    }
    if (m_groupBacklightAssembly) {
        m_groupBacklightAssembly->setVisible(!doubleSided);
    }

    // 更新基础参数分组标题以提示当前编辑的是正面还是背面
    if (m_groupBasic) {
        if (doubleSided) {
            m_groupBasic->setTitle(m_previewSide == BoardSide::Back
                ? AppLang::tr("基础参数：背面（独立）", "Basic Parameters: Back (Independent)")
                : AppLang::tr("基础参数：正面（独立）", "Basic Parameters: Front (Independent)"));
        } else {
            m_groupBasic->setTitle(AppLang::tr("基础参数：全局", "Basic Parameters: Global"));
        }
    }

    updateLayerPanelTitles();
    updatePreviewHeaderUi();
}

void MainWindow::setArtMode(ArtMode mode, bool interactivePrompt) {
    if (isTutorialBasicModeLocked() && mode != ArtMode::Backlit) {
        updateModeUIState();
        return;
    }
    if (mode == m_artMode) {
        updateModeUIState();
        return;
    }

    cancelRegionGesture();
    m_isPlacing = false;

    if (mode == ArtMode::DoubleSided) {
        saveActiveSideFromUI();
        if (!m_sides[0].origin.isNull() && m_sides[1].origin.isNull()) {
            if (interactivePrompt) {
                // 直接打开完整的导入与板框裁剪窗口（默认切到背面页签，但不锁定正面、板框或尺寸，均可自由调节）
                if (openBoardCropDialog(/*forceDoubleSided=*/true, /*initialActiveSide=*/1, /*preserveBackControls=*/false)) {
                    return;
                }
                const auto ret = QMessageBox::question(
                    this,
                    AppLang::tr("未选择背面图片", "No Back Image Selected"),
                    AppLang::tr("是否将当前正面图片复制为初始背面图片？\n选择“否”将保持透光艺术画模式。",
                                "Use the current Front image as the initial Back image?\nChoose 'No' to stay in Backlit Art mode."),
                    QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::Yes);
                if (ret != QMessageBox::Yes) {
                    QSignalBlocker b(combo_artMode);
                    if (combo_artMode) combo_artMode->setCurrentIndex(0);
                    return;
                }
            }
            // 复制正面图作为初始背面图并落盘到 temp/source_back.png
            initTempWorkspace();
            m_sides[1].origin = m_sides[0].origin.copy();
            m_sides[1].originalSourcePath = m_sides[0].originalSourcePath;
            m_sides[1].cropZoom = m_sides[0].cropZoom;
            m_sides[1].cropPanNorm = m_sides[0].cropPanNorm;
            m_sides[1].regions.clear(m_sides[1].origin.size());
            const QString backTemp = QDir(m_tempDirPath).filePath(QStringLiteral("source_back.png"));
            if (m_sides[1].origin.save(backTemp, "PNG")) {
                m_sides[1].tempImagePath = backTemp;
                m_sides[1].tempImageMTimeMs = fileStampMs(QFileInfo(backTemp));
                m_sides[1].tempImageSize = QFileInfo(backTemp).size();
            }
        }
        m_artMode = ArtMode::DoubleSided;
        m_previewSide = BoardSide::Front;
        loadActiveSideToUI();
        updateModeUIState();
        refreshRegionUI();
        if (!m_origin.isNull()) {
            renderBothSidesIfSharedChanged();
        } else {
            syncArgsToJson();
        }
    } else {
        // DoubleSided -> Backlit：先保存当前面，切回正面
        saveActiveSideFromUI();
        m_artMode = ArtMode::Backlit;
        m_previewSide = BoardSide::Front;
        loadActiveSideToUI();
        updateModeUIState();
        refreshRegionUI();
        if (!m_origin.isNull()) {
            updateProcess();
        } else {
            syncArgsToJson();
        }
    }
}

void MainWindow::setSilkMode(SilkMode mode) {
    if (isTutorialBasicModeLocked() && mode != SilkMode::Normal) {
        updateModeUIState();
        return;
    }
    if (mode == m_silkMode) {
        updateModeUIState();
        return;
    }

    if (mode == SilkMode::Color) {
        if (combo_surfaceFinish) m_savedNormalFinishIndex = combo_surfaceFinish->currentIndex();
        m_silkMode = SilkMode::Color;
    } else {
        m_silkMode = SilkMode::Normal;
        if (combo_surfaceFinish && m_savedNormalFinishIndex >= 0 && m_savedNormalFinishIndex < combo_surfaceFinish->count()) {
            QSignalBlocker b(combo_surfaceFinish);
            combo_surfaceFinish->setCurrentIndex(m_savedNormalFinishIndex);
        }
    }

    updateModeUIState();
    refreshRegionUI();
    if (!m_origin.isNull()) {
        renderBothSidesIfSharedChanged();
    } else {
        syncArgsToJson();
    }
}

void MainWindow::updatePreviewEmptyState() {
    if (!m_previewStack) return;
    const bool hasAnyImage = !m_origin.isNull()
        || (m_previewMode == PreviewMode::Mode3D && (!m_sides[0].origin.isNull() || !m_sides[1].origin.isNull()));
    if (!hasAnyImage) {
        if (m_emptyPreviewPage) {
            m_previewStack->setCurrentWidget(m_emptyPreviewPage);
        }
        return;
    }
    m_previewStack->setCurrentIndex(m_previewMode == PreviewMode::Mode3D ? 1 : 0);
}

void MainWindow::setPreviewMode(PreviewMode mode) {
    m_previewMode = mode;
    updatePreviewEmptyState();
    updatePreviewHeaderUi();

    if (mode == PreviewMode::Mode3D) {
        cancelRegionGesture();
        m_isPlacing = false;
        if (!m_origin.isNull()) {
            renderInactiveSideIfNeeded();
            if (m_3dDirty || (m_pcb3dWidget && !m_pcb3dWidget->hasBoard())) {
                sync3DPreview(true);
            }
        }
    } else {
        const QImage disp = current2DDisplayComposite();
        if (!disp.isNull()) {
            updateCompositePreview(disp);
        }
    }
}

void MainWindow::setPreviewSide(BoardSide side) {
    const bool sideChanged = (side != m_previewSide);

    if (isDoubleSidedMode()) {
        if (sideChanged) {
            // 切换板面时丢弃尚未执行的渐进细化，避免旧面的排队帧在新面继续执行并写入导出缓存。
            m_progressiveRenderController.invalidate();
            cancelRegionGesture();
            m_sliderBefore.reset();
            m_historySlider.clear();
            saveActiveSideFromUI();
            m_previewSide = side;
            loadActiveSideToUI();
            updateModeUIState();
            refreshRegionUI();

            if (!m_origin.isNull()) {
                SideDocument& cur = m_sides[activeSideIndex()];
                if (cur.previewComposite.isNull() || cur.rawCopper.isNull()) {
                    updateProcess();
                } else {
                    m_previewComposite = cur.previewComposite;
                    m_previewLayers = cur.previewLayers;
                    if (m_previewMode == PreviewMode::Mode2D) {
                        updateCompositePreview(current2DDisplayComposite());
                    }
                    const QString kCopper = m_layerPreviewKeys.value(l_copper);
                    const QString kMask   = m_layerPreviewKeys.value(l_mask);
                    const QString kSilk   = m_layerPreviewKeys.value(l_silk);
                    if (m_previewLayers.contains(kCopper)) updateLayerPreview(l_copper, m_previewLayers[kCopper], m_layerPreviewStates[l_copper]);
                    if (m_previewLayers.contains(kMask))   updateLayerPreview(l_mask,   m_previewLayers[kMask],   m_layerPreviewStates[l_mask]);
                    if (m_previewLayers.contains(kSilk))   updateLayerPreview(l_silk,   m_previewLayers[kSilk],   m_layerPreviewStates[l_silk]);
                }
            }
        } else {
            updatePreviewHeaderUi();
        }
        if (m_previewMode == PreviewMode::Mode3D && m_pcb3dWidget) {
            if (side == BoardSide::Front) m_pcb3dWidget->animateToFront();
            else m_pcb3dWidget->animateToBack();
        }
    } else {
        // 透光艺术画模式：参数始终编辑正面，但 2D 可切换预览正面或背面，3D 可旋转到正面或背面
        m_previewSide = side;
        updatePreviewHeaderUi();
        if (m_previewMode == PreviewMode::Mode2D) {
            if (side == BoardSide::Back) {
                cancelRegionGesture();
                m_isPlacing = false;
            }
            const QImage disp = current2DDisplayComposite();
            if (!disp.isNull()) {
                updateCompositePreview(disp);
            }
        } else if (m_pcb3dWidget) {
            if (side == BoardSide::Front) m_pcb3dWidget->animateToFront();
            else m_pcb3dWidget->animateToBack();
        }
    }
    if (m_tutorial && m_tutorial->isActive()) {
        if (side == BoardSide::Back && m_tutorial->currentStepId() == QStringLiteral("backlit_trans")) {
            m_tut.visitedBackForTrans = true;
        }
        m_tutorial->refreshGeometryAndStatus();
    }
}

void MainWindow::renderInactiveSideIfNeeded() {
    if (!isDoubleSidedMode()) return;
    const int activeIdx = activeSideIndex();
    const int otherIdx = 1 - activeIdx;
    if (m_sides[otherIdx].origin.isNull()) return;
    if (!m_sides[otherIdx].rawCopper.isNull() && !m_sides[otherIdx].previewComposite.isNull()
        && m_sides[otherIdx].exportLayers.size() >= 3
        && m_sides[otherIdx].fullResolutionGeneration == m_progressiveRenderController.currentGeneration()
        && m_sides[otherIdx].rawCopper.size() == m_sides[otherIdx].origin.size()) {
        return;
    }

    saveActiveSideFromUI();
    const BoardSide savedSide = m_previewSide;
    const bool prevSuppress = m_suppressPreviewUpdate;
    const bool prevApplying = m_isApplyingArgs;

    m_suppressPreviewUpdate = true;
    m_isApplyingArgs = true;
    m_previewSide = (otherIdx == 1) ? BoardSide::Back : BoardSide::Front;
    loadActiveSideToUI();
    renderAtSize(m_origin.size(), m_progressiveRenderController.currentGeneration(), true);

    m_previewSide = savedSide;
    loadActiveSideToUI();
    m_isApplyingArgs = prevApplying;
    m_suppressPreviewUpdate = prevSuppress;
    updateModeUIState();
}

void MainWindow::renderBothSidesIfSharedChanged() {
    if (m_origin.isNull()) {
        if (!m_isApplyingArgs) syncArgsToJson();
        return;
    }
    if (isDoubleSidedMode() && !m_sides[1 - activeSideIndex()].origin.isNull()) {
        // 先清空另一面缓存以强制按最新共享工艺（沉金/阻焊色/丝印模式/自定义色值/板框外形）重算
        const int otherIdx = 1 - activeSideIndex();
        m_sides[otherIdx].rawCopper = QImage();
        m_sides[otherIdx].previewComposite = QImage();
        m_sides[otherIdx].previewComposite3D = QImage();
        m_sides[otherIdx].exportLayers.clear();
        renderInactiveSideIfNeeded();
    }
    updateProcess();
}

BoardShapeConfig MainWindow::currentBoardShape() const {
    BoardShapeConfig cfg;
    if (s_cornerRadius) cfg.cornerRadiusPct = s_cornerRadius->value();
    if (check_holeEnable) cfg.holeEnabled = check_holeEnable->isChecked();
    if (combo_holeShape) cfg.holeShape = combo_holeShape->currentIndex();
    if (combo_holePreset) cfg.holePreset = combo_holePreset->currentIndex();
    if (s_holePosX) cfg.holePosXPct = s_holePosX->value();
    if (s_holePosY) cfg.holePosYPct = s_holePosY->value();
    if (s_holeDiameter) cfg.holeDiameterPct = s_holeDiameter->value();
    if (s_holeSlotLength) cfg.holeSlotLengthPct = s_holeSlotLength->value();
    if (check_holeExternalTab) cfg.holeExternalTab = check_holeExternalTab->isChecked();
    if (check_holeMetalRing) cfg.holeMetalRing = check_holeMetalRing->isChecked();
    if (s_holeRingWidth) cfg.holeRingWidthPct = s_holeRingWidth->value();
    cfg.physicalWidthMm = m_boardPhysicalWidthMm;
    cfg.physicalHeightMm = m_boardPhysicalHeightMm;
    cfg.customOutlineNorm = m_boardCustomOutlineNorm;
    return cfg;
}

void MainWindow::applyBoardShapeToUI(const BoardShapeConfig& cfg) {
    auto setSlider = [this](QSlider* s, int value) {
        if (!s) return;
        const int clamped = qBound(s->minimum(), value, s->maximum());
        QSignalBlocker b(s);
        s->setValue(clamped);
        updateSliderLabelText(s);
    };
    const bool prevApplying = m_isApplyingArgs;
    m_isApplyingArgs = true;

    m_boardPhysicalWidthMm = cfg.physicalWidthMm;
    m_boardPhysicalHeightMm = cfg.physicalHeightMm;
    m_boardCustomOutlineNorm = cfg.customOutlineNorm;
    setSlider(s_cornerRadius, cfg.cornerRadiusPct);
    if (check_holeEnable) {
        QSignalBlocker b(check_holeEnable);
        check_holeEnable->setChecked(cfg.holeEnabled);
    }
    if (combo_holeShape) {
        QSignalBlocker b(combo_holeShape);
        combo_holeShape->setCurrentIndex(qBound(0, cfg.holeShape, qMax(0, combo_holeShape->count() - 1)));
    }
    if (combo_holePreset) {
        QSignalBlocker b(combo_holePreset);
        combo_holePreset->setCurrentIndex(qBound(0, cfg.holePreset, qMax(0, combo_holePreset->count() - 1)));
    }
    if (check_holeExternalTab) {
        QSignalBlocker b(check_holeExternalTab);
        check_holeExternalTab->setChecked(cfg.holeExternalTab);
    }
    setSlider(s_holePosX, cfg.holePosXPct);
    setSlider(s_holePosY, cfg.holePosYPct);
    setSlider(s_holeDiameter, cfg.holeDiameterPct);
    updateSlotLengthRange();
    setSlider(s_holeSlotLength, cfg.holeSlotLengthPct);
    if (check_holeMetalRing) {
        QSignalBlocker b(check_holeMetalRing);
        check_holeMetalRing->setChecked(cfg.holeMetalRing);
    }
    setSlider(s_holeRingWidth, cfg.holeRingWidthPct);
    updateBoardShapeControlState();

    m_isApplyingArgs = prevApplying;
}

void MainWindow::updateBoardShapePresetCoords() {
    if (!combo_holePreset || combo_holePreset->currentIndex() == BoardShapeConfig::Custom) return;
    const BoardShapeConfig cfg = currentBoardShape();
    const QSize refSize = !m_sides[0].origin.isNull()
        ? m_sides[0].origin.size()
        : (!m_origin.isNull() ? m_origin.size() : QSize(1000, 1000));
    int xPct = cfg.holePosXPct;
    int yPct = cfg.holePosYPct;
    BoardShape::computePresetHolePercent(cfg, refSize, xPct, yPct);
    if (s_holePosX) {
        QSignalBlocker b(s_holePosX);
        s_holePosX->setValue(xPct);
        updateSliderLabelText(s_holePosX);
    }
    if (s_holePosY) {
        QSignalBlocker b(s_holePosY);
        s_holePosY->setValue(yPct);
        updateSliderLabelText(s_holePosY);
    }
}

void MainWindow::updateSlotLengthRange() {
    if (!s_holeSlotLength) return;
    const BoardShapeConfig cfg = currentBoardShape();
    const QSize refSize = !m_sides[0].origin.isNull()
        ? m_sides[0].origin.size()
        : (!m_origin.isNull() ? m_origin.size() : QSize(1000, 1000));
    const int minPct = qMax(6, cfg.holeDiameterPct + 2);
    const int maxPct = qMax(minPct, BoardShape::computeMaxSlotLengthPct(cfg, refSize));
    QSignalBlocker b(s_holeSlotLength);
    if (s_holeSlotLength->minimum() != minPct || s_holeSlotLength->maximum() != maxPct) {
        s_holeSlotLength->setRange(minPct, maxPct);
    }
    if (s_holeSlotLength->value() > maxPct) {
        s_holeSlotLength->setValue(maxPct);
    } else if (s_holeSlotLength->value() < minPct) {
        s_holeSlotLength->setValue(minPct);
    }
    updateSliderLabelText(s_holeSlotLength);
}

void MainWindow::updateBoardShapeControlState() {
    const bool holeOn = check_holeEnable && check_holeEnable->isChecked();
    const bool ringOn = check_holeMetalRing && check_holeMetalRing->isChecked();
    const bool isSlot = combo_holeShape && combo_holeShape->currentIndex() == BoardShapeConfig::Slot;
    if (m_holeDetailWidget) m_holeDetailWidget->setVisible(holeOn);
    if (s_holeDiameter) {
        s_holeDiameter->setProperty("titleZh", isSlot ? QStringLiteral("开槽宽度 (% 短边)") : QStringLiteral("孔径 (% 短边)"));
        s_holeDiameter->setProperty("titleEn", isSlot ? QStringLiteral("Slot Width (% Short Edge)") : QStringLiteral("Hole Diameter (% Short Edge)"));
        updateSliderLabelText(s_holeDiameter);
    }
    updateSlotLengthRange();
    if (s_holeSlotLength) {
        s_holeSlotLength->setVisible(holeOn && isSlot);
        if (QLabel* lbl = s_holeSlotLength->property("valueLabel").value<QLabel*>()) {
            lbl->setVisible(holeOn && isSlot);
        }
    }
    if (s_holeRingWidth) {
        s_holeRingWidth->setEnabled(holeOn && ringOn);
        if (QLabel* lbl = s_holeRingWidth->property("valueLabel").value<QLabel*>()) {
            lbl->setEnabled(holeOn && ringOn);
        }
    }
}

void MainWindow::buildBacklitBackPreview(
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
    QImage& outBackEmissive) const
{
    if (rawBottom.isNull()) {
        outBackComposite2D = QImage();
        outBackComposite3D = QImage();
        outFrontEmissive = QImage();
        outBackEmissive = QImage();
        return;
    }

    const int w = rawBottom.width();
    const int h = rawBottom.height();
    const QColor maskColor = ImageProcessor::getSolderMaskColor(maskColorName);
    const QColor bareColor = ImageProcessor::getBareSubstrateColor();
    const bool isWhiteMask = (maskColorName == QStringLiteral("白色"));
    const QColor pixelBase(40, 35, 25);
    const int wTop = isWhiteMask ? 250 : 205;
    const int wBase = 255 - wTop;
    const QRgb maskClosedRgb = qRgb(
        (pixelBase.red() * wBase + maskColor.red() * wTop) / 255,
        (pixelBase.green() * wBase + maskColor.green() * wTop) / 255,
        (pixelBase.blue() * wBase + maskColor.blue() * wTop) / 255);
    const QRgb bareRgb = bareColor.rgb();

    QImage backCleanUnmirrored(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y) {
        const QRgb *bLine = reinterpret_cast<const QRgb*>(rawBottom.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb*>(backCleanUnmirrored.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const bool open = (bLine[x] & 0xFFu) > 128u;
            dst[x] = open ? bareRgb : maskClosedRgb;
        }
    }

    QImage back2DUnmirrored = backCleanUnmirrored;

    outFrontEmissive = QImage(w, h, QImage::Format_RGBA8888);
    outFrontEmissive.fill(Qt::transparent);
    outBackEmissive = QImage(w, h, QImage::Format_RGBA8888);
    outBackEmissive.fill(Qt::transparent);

    if (lightsEnabled && !strips.isEmpty() && ledRadVal > 0 && ledIntensity > 0) {
        QVector<float> aAcc(w * h, 0.0f);
        QVector<float> rAcc(w * h, 0.0f);
        QVector<float> gAcc(w * h, 0.0f);
        QVector<float> bAcc(w * h, 0.0f);

        const float intensityNorm = qBound(0.0f, float(ledIntensity) / 255.0f, 1.0f);
        const float radF = float(ledRadVal);

        for (const LEDStrip& s : strips) {
            const int minx = qMax(0, qMin(s.start.x(), s.end.x()) - ledRadVal);
            const int maxx = qMin(w - 1, qMax(s.start.x(), s.end.x()) + ledRadVal);
            const int miny = qMax(0, qMin(s.start.y(), s.end.y()) - ledRadVal);
            const int maxy = qMin(h - 1, qMax(s.start.y(), s.end.y()) + ledRadVal);
            const float sx = float(s.start.x()), sy = float(s.start.y());
            const float ex = float(s.end.x()), ey = float(s.end.y());
            const float cr = float(s.color.red());
            const float cg = float(s.color.green());
            const float cb = float(s.color.blue());

            for (int y = miny; y <= maxy; ++y) {
                const int row = y * w;
                for (int x = minx; x <= maxx; ++x) {
                    const float d = LEDLayoutEngine::distanceToSegmentF(float(x), float(y), sx, sy, ex, ey);
                    if (d >= radF) continue;
                    const float atten = LEDLayoutEngine::computeBacklightAttenuation(d, radF) * intensityNorm;
                    if (atten <= 0.004f) continue;
                    const int idx = row + x;
                    aAcc[idx] += atten;
                    rAcc[idx] += cr * atten;
                    gAcc[idx] += cg * atten;
                    bAcc[idx] += cb * atten;
                }
            }
        }

        for (int y = 0; y < h; ++y) {
            QRgb *dstBack2D = reinterpret_cast<QRgb*>(back2DUnmirrored.scanLine(y));
            const QRgb *bLine = reinterpret_cast<const QRgb*>(rawBottom.constScanLine(y));
            const QRgb *cLine = rawCopper.isNull() ? nullptr : reinterpret_cast<const QRgb*>(rawCopper.constScanLine(y));
            uchar *frontEm = outFrontEmissive.scanLine(y);
            uchar *backEm  = outBackEmissive.scanLine(y);
            const int row = y * w;
            for (int x = 0; x < w; ++x) {
                const int idx = row + x;
                const float totalW = aAcc[idx];
                if (totalW <= 0.004f) continue;
                const float invW = 1.0f / totalW;
                const int ovR = qBound(0, int(std::round(rAcc[idx] * invW)), 255);
                const int ovG = qBound(0, int(std::round(gAcc[idx] * invW)), 255);
                const int ovB = qBound(0, int(std::round(bAcc[idx] * invW)), 255);
                const float clampedW = qBound(0.0f, totalW, 1.0f);

                const bool bottomOpen = (bLine[x] & 0xFFu) > 128u;
                const bool copperOn = cLine ? ((cLine[x] & 0xFFu) > 128u) : false;

                // 背面：仅对透光开窗裸露 FR4 给克制通透受光，绝不向不透明阻焊铺雾状光晕
                if (bottomOpen) {
                    const int baseR = qRed(dstBack2D[x]);
                    const int baseG = qGreen(dstBack2D[x]);
                    const int baseB = qBlue(dstBack2D[x]);
                    const float bf = clampedW * 0.72f;
                    dstBack2D[x] = qRgb(
                        qBound(0, int(std::round(ovR * bf + baseR * (1.0f - bf))), 255),
                        qBound(0, int(std::round(ovG * bf + baseG * (1.0f - bf))), 255),
                        qBound(0, int(std::round(ovB * bf + baseB * (1.0f - bf))), 255));

                    const int o = x * 4;
                    backEm[o + 0] = uchar(ovR);
                    backEm[o + 1] = uchar(ovG);
                    backEm[o + 2] = uchar(ovB);
                    // 3D 背面主要由实体细圆柱灯条本身呈现发光，透光窗仅给极克制的接触透亮（无雾感）
                    backEm[o + 3] = uchar(qBound(0, int(std::round(clampedW * 110.0f)), 255));
                }

                // 正面透光：严格仅在“背面开窗 且 正面无铜”的窗口清晰透出背光（零光晕、零发雾）
                if (bottomOpen && !copperOn) {
                    const int o = x * 4;
                    frontEm[o + 0] = uchar(ovR);
                    frontEm[o + 1] = uchar(ovG);
                    frontEm[o + 2] = uchar(ovB);
                    frontEm[o + 3] = uchar(qBound(0, int(std::round(clampedW * 255.0f)), 255));
                }
            }
        }

        // 仅在 2D 背面图绘制细灯条位置标线；3D 背面由真实立体细圆柱灯条几何体呈现，不往贴图上画平面线
        if (show2DOverlay) {
            QPainter p(&back2DUnmirrored);
            p.setRenderHint(QPainter::Antialiasing);
            const qreal lineW = qBound<qreal>(2.0, double(w) / 360.0, 5.0);
            const qreal capR = lineW * 0.75;
            for (const LEDStrip& s : strips) {
                p.setPen(QPen(QColor(22, 22, 24, 210), lineW + 2.0, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(s.start, s.end);
                p.setPen(QPen(s.color, lineW, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(s.start, s.end);
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(210, 200, 170, 230));
                p.drawEllipse(QPointF(s.start), capR, capR);
                p.drawEllipse(QPointF(s.end), capR, capR);
            }
            p.end();
        }
    }

    // 翻转成水平镜像，匹配真实翻看 PCB 背面以及 3D 背面视角
    outBackComposite2D = back2DUnmirrored.mirrored(true, false);
    outBackComposite3D = backCleanUnmirrored.mirrored(true, false);
}

void MainWindow::sync3DPreview(bool force) {
    if (!m_pcb3dWidget) return;
    if (!force && !m_3dDirty) return;

    const SideDocument& frontDoc = m_sides[0];
    if (frontDoc.origin.isNull() || frontDoc.previewComposite.isNull()) {
        m_pcb3dWidget->clearBoard();
        m_3dDirty = false;
        return;
    }

    const QString finishKey = currentSurfaceFinishKey();
    const Pcb3DPreviewWidget::SurfaceFinish finish =
        finishKey.contains(QStringLiteral("喷锡")) ? Pcb3DPreviewWidget::SurfaceFinish::HASL
      : finishKey.contains(QStringLiteral("OSP"))  ? Pcb3DPreviewWidget::SurfaceFinish::OSP
      : Pcb3DPreviewWidget::SurfaceFinish::ENIG;

    const QString maskColorName = currentMaskColorKey();
    const QColor maskColor = ImageProcessor::getSolderMaskColor(maskColorName);
    const QColor metalColor = ImageProcessor::getMetalRenderColor(finishKey);
    const QColor bareColor = ImageProcessor::getBareSubstrateColor();
    const bool colorSilk = isColorSilkMode();

    Pcb3DPreviewWidget::FaceInput frontIn;
    frontIn.valid = true;
    frontIn.albedo = !frontDoc.previewComposite3D.isNull() ? frontDoc.previewComposite3D : frontDoc.previewComposite;
    frontIn.copperMask = frontDoc.rawCopper;
    frontIn.maskOpenMask = frontDoc.rawMask;
    frontIn.silkMask = frontDoc.rawSilk;
    frontIn.emissiveGlow = isDoubleSidedMode() ? QImage() : frontDoc.ledGlowMap;
    frontIn.colorSilk = colorSilk;
    frontIn.isBacklitBack = false;
    frontIn.mirrorU = false;
    frontIn.artSize = frontDoc.origin.size();

    Pcb3DPreviewWidget::FaceInput backIn;
    if (isDoubleSidedMode() && !m_sides[1].previewComposite.isNull()) {
        const SideDocument& backDoc = m_sides[1];
        backIn.valid = true;
        backIn.albedo = !backDoc.previewComposite3D.isNull() ? backDoc.previewComposite3D : backDoc.previewComposite;
        backIn.copperMask = backDoc.rawCopper;
        backIn.maskOpenMask = backDoc.rawMask;
        backIn.silkMask = backDoc.rawSilk;
        backIn.colorSilk = colorSilk;
        backIn.isBacklitBack = false;
        backIn.mirrorU = false; // 双面艺术画背面在 3D 翻到背面时正向阅读
        backIn.artSize = backDoc.origin.size();
    } else if (!m_backlitBackPreview.isNull()) {
        backIn.valid = true;
        // m_backlitBackPreview 已镜像用于 2D 翻看；传给 3D 时直接使用（mirrorU=false）即可与正面透光窗 1:1 正对！
        backIn.albedo = !m_backlitBackPreview3D.isNull() ? m_backlitBackPreview3D : m_backlitBackPreview;
        backIn.maskOpenMask = frontDoc.rawBottom.mirrored(true, false);
        backIn.emissiveGlow = m_backlitBackEmissive.isNull() ? QImage() : m_backlitBackEmissive.mirrored(true, false);
        backIn.colorSilk = false;
        backIn.isBacklitBack = true;
        backIn.mirrorU = false;
        backIn.artSize = frontDoc.origin.size();
    }

    const BoardShapeConfig boardShapeCfg = currentBoardShape();
    m_pcb3dWidget->setBoardData(frontIn, backIn, finish, maskColor, metalColor, bareColor, m_previewSmooth, boardShapeCfg);

    BacklightAssemblyConfig blCfg = currentBacklightAssembly();
    if (isDoubleSidedMode()) blCfg.enabled = false;
    const QVector<QPointF> standoffsNorm = (!frontDoc.origin.isNull() && blCfg.enabled)
        ? BacklightAssembly::computeStandoffPositionsNorm(blCfg, boardShapeCfg, frontDoc.origin.size())
        : QVector<QPointF>();
    m_pcb3dWidget->setBacklightAssembly(blCfg, standoffsNorm);

    // 透光艺术画模式且开启灯光时，把背面光源实体（贴片 LED / 固定灯丝 / 自由灯条）传给 3D 渲染器
    QVector<Pcb3DPreviewWidget::LedStrip3D> strips3d;
    const bool show3DLeds = !isDoubleSidedMode()
        && check_lightEnable && check_lightEnable->isChecked()
        && !m_ledStrips.isEmpty()
        && !frontDoc.origin.isNull();
    if (show3DLeds) {
        const double invArtW = 1.0 / double(qMax(1, frontDoc.origin.width()));
        const double invArtH = 1.0 / double(qMax(1, frontDoc.origin.height()));
        strips3d.reserve(m_ledStrips.size());
        for (const LEDStrip& s : m_ledStrips) {
            Pcb3DPreviewWidget::LedStrip3D s3;
            s3.startNorm = QPointF((double(s.start.x()) + 0.5) * invArtW,
                                   (double(s.start.y()) + 0.5) * invArtH);
            s3.endNorm   = QPointF((double(s.end.x())   + 0.5) * invArtW,
                                   (double(s.end.y())   + 0.5) * invArtH);
            s3.color            = s.color;
            s3.isPoint          = s.isPoint;
            s3.filamentLengthMm = s.filamentLengthMm;
            s3.smdPackage       = s.smdPackage;
            strips3d.append(s3);
        }
    }
    m_pcb3dWidget->setBackLedStrips(strips3d);
    m_3dDirty = false;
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
    // 过期代次的请求直接丢弃（例如切换板面后残留的细化阶段）。
    if (generation != m_progressiveRenderController.currentGeneration()) {
        return;
    }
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
    const bool colorSilk = isColorSilkMode();
    const bool doubleSided = isDoubleSidedMode();
    const int sideIdx = activeSideIndex();
    const bool isBackSide = doubleSided && (sideIdx == 1);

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
    // 彩色丝印模式下禁用所有丝印阈值判定，确保非金属区域不走单色丝印通道，且保留敷铜层较深判定（供 3D 35μm 铜厚微起伏）
    int silkThresh = colorSilk ? Regions::SilkDisableThreshold : s_silk->value();
    int transThresh = s_trans->value();
    // 对高分辨率源图按短边做温和比例适配，确保同一散射半径在不同分辨率下透光范围一致
    const double resRadScale = qMax(1.0, double(qMin(m_origin.width(), m_origin.height())) / 720.0);
    const int radVal = qMax(1, qRound(s_ledRad->value() * resRadScale * renderScale));
    // 灯光开关仅在透光艺术画模式生效，双面艺术画不使用透光与灯光
    const bool lightsEnabled = !doubleSided
        && check_lightEnable
        && check_lightEnable->isChecked();
    const bool showOverlay = lightsEnabled
        && check_showLEDOverlay
        && check_showLEDOverlay->isChecked();

    // 使用 ImageProcessor 处理图像
    QImage imgCopper, imgMask, imgSilk, imgBottom, imgComp;

    Regions::RenderContext regionContext;
    Regions::Parameters globals = globalRegionParameters();
    if (colorSilk) globals[Regions::Silk] = Regions::SilkDisableThreshold;
    Regions::Mesh globalMeshSettings = globalMesh();
    if (colorSilk) globalMeshSettings.enabled = false;
    // 全局网点让整张图都走区域通道（区域网点仍可在自己范围内覆盖）。
    const bool hasEdgeOverrides = std::any_of(m_regions.items.cbegin(), m_regions.items.cend(),
        [](const Regions::Region& region) { return region.edge.overrideGlobal || region.edge.excludeStroke; });
    const bool regional = m_regions.hasOffsets() || (!colorSilk && (m_regions.hasMesh() || globalMeshSettings.enabled));
    const bool owned = regional || hasEdgeOverrides;
    regionContext.edges.insert(0, globalEdge);
    regionContext.parameters.insert(0, globals);
    if (owned) {
        regionContext.owners = m_regions.owners(renderOrigin.size());
        regionContext.revision = m_regions.revision;
        for (const Regions::Region& region : m_regions.items) {
            Regions::Parameters eff = Regions::effective(globals, region);
            if (colorSilk) eff[Regions::Silk] = Regions::SilkDisableThreshold;
            regionContext.parameters.insert(region.id, eff);
            regionContext.edges.insert(region.id, region.edge.resolvedAgainst(globalEdge));
            Regions::Mesh scaledMesh = region.mesh.resolvedAgainst(globalMeshSettings);
            if (colorSilk) scaledMesh.enabled = false;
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
        const int edgeSpeckMinAreaOrig = (check_edgeSpeckEnable && check_edgeSpeckEnable->isChecked() && s_edgeSpeckArea)
            ? s_edgeSpeckArea->value() : 0;
        const double edgeAreaRatio = (m_origin.width() > 0 && m_origin.height() > 0)
            ? (double(renderOrigin.width()) * double(renderOrigin.height()))
                / (double(m_origin.width()) * double(m_origin.height()))
            : 1.0;
        const int edgeSpeckMinAreaScaled = (edgeSpeckMinAreaOrig > 0)
            ? qMax(1, int(std::llround(double(edgeSpeckMinAreaOrig) * edgeAreaRatio))) : 0;
        auto filterEdgeMaskSpecks = [](QImage& mask, int minAreaPx) {
            if (minAreaPx <= 1 || mask.isNull()) return;
            const int mw = mask.width();
            const int mh = mask.height();
            if (mw <= 0 || mh <= 0) return;
            const size_t total = size_t(mw) * size_t(mh);
            std::vector<uint8_t> visited(total, 0);
            std::vector<int> queue;
            std::vector<int> comp;
            queue.reserve(256);
            comp.reserve(256);
            static constexpr int dx8[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
            static constexpr int dy8[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
            for (int y = 0; y < mh; ++y) {
                const uchar* row = mask.constScanLine(y);
                for (int x = 0; x < mw; ++x) {
                    const size_t startIdx = size_t(y) * size_t(mw) + size_t(x);
                    if (row[x] == 0 || visited[startIdx]) continue;
                    visited[startIdx] = 1;
                    queue.clear();
                    comp.clear();
                    queue.push_back(int(startIdx));
                    size_t head = 0;
                    while (head < queue.size()) {
                        const int cur = queue[head++];
                        comp.push_back(cur);
                        const int cx = cur % mw;
                        const int cy = cur / mw;
                        for (int d = 0; d < 8; ++d) {
                            const int nx = cx + dx8[d];
                            const int ny = cy + dy8[d];
                            if (nx < 0 || ny < 0 || nx >= mw || ny >= mh) continue;
                            const size_t nidx = size_t(ny) * size_t(mw) + size_t(nx);
                            if (visited[nidx]) continue;
                            if (mask.constScanLine(ny)[nx] == 0) continue;
                            visited[nidx] = 1;
                            queue.push_back(int(nidx));
                        }
                    }
                    if (int(comp.size()) < minAreaPx) {
                        for (int idx : comp) {
                            mask.scanLine(idx / mw)[idx % mw] = 0;
                        }
                    }
                }
            }
        };

        const quint32* owners = regionContext.owners.constData();
        for (auto group = groups.cbegin(); group != groups.cend(); ++group) {
            const auto [minimum, maximum, mode, useMetal, width, exposeMetal] = group.key();
            // 彩色丝印模式下，所有涉及丝印的操作均失效（非金属边缘即丝印描边/增强，直接跳过）
            if (colorSilk && !useMetal) continue;
            const auto edgeMode = mode == 0 ? EdgeSharpener::OperationMode::StrokeCanny : EdgeSharpener::OperationMode::EdgeEnhance;
            QImage edgeMask = m_edgeSharpener.buildEdgeMaskForImage(renderOrigin, edgeMode, minimum, maximum,
                m_edgePrefilterEnabled, m_edgePrefilterKernelSize, m_edgePrefilterSigma);
            if (width > 1) edgeMask = EdgeSharpener::thickenMask(edgeMask, width, m_edgeCorner);
            if (edgeSpeckMinAreaScaled > 1) filterEdgeMaskSpecks(edgeMask, edgeSpeckMinAreaScaled);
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
    // 曲线平滑会造出“平滑前不存在”的材质组合，合成预览必须能取到权威颜色，
    // 否则图层已改而合成图保留旧色，与导出结果不一致。
    QRgb smootherLut[16];
    ImageProcessor::buildSmootherLut(smootherLut, maskColorName, finishType, isWhiteMask);
    if (smoothGroups.size() == 1 && smoothGroups.first().size() == regionContext.edges.size()) {
        EdgeSmoother::apply(smoothLayers, &imgComp, smoothGroups.firstKey(), smootherLut);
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
            if (!EdgeSmoother::applyMasked(workLayers, &work[4], group.key(), croppedAllow, smootherLut)) continue;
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
            SpeckFilter::apply(speckLayers, &imgComp, speckOptions, smootherLut);
        }
    } else if (globalSpeckArea > 0) {
        SpeckFilter::Options speckOptions;
        speckOptions.globalMinArea = scaleSpeckArea(globalSpeckArea);
        QVector<QImage*> speckLayers{&imgCopper, &imgMask, &imgSilk, &imgBottom};
        SpeckFilter::apply(speckLayers, &imgComp, speckOptions, smootherLut);
    }

    // 网点系统在边缘操作（金属勾线）、曲线边缘、细碎小点清理之后统一执行：
    // 1. 彩色丝印模式下跳过全部网点渲染；
    // 2. 严格跳过所有裸露金属（基础沉金 + 金属勾线 + 平滑后金属线）与裸露基材，绝不产生金属色网点。
    if (!colorSilk && (globalMeshSettings.enabled || m_regions.hasMesh())) {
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

    // 提高兼容性：在原本丝印底下直接接基材的位置加上阻焊层（不盖住裸露金属），呈现效果保持不变。
    if (m_compatMode && !colorSilk && !imgSilk.isNull() && !imgMask.isNull() && !imgCopper.isNull()) {
        const int cw = qMin(imgSilk.width(), qMin(imgMask.width(), imgCopper.width()));
        const int ch = qMin(imgSilk.height(), qMin(imgMask.height(), imgCopper.height()));
        for (int y = 0; y < ch; ++y) {
            const QRgb* ls = reinterpret_cast<const QRgb*>(imgSilk.constScanLine(y));
            const QRgb* lc = reinterpret_cast<const QRgb*>(imgCopper.constScanLine(y));
            QRgb* lm = reinterpret_cast<QRgb*>(imgMask.scanLine(y));
            for (int x = 0; x < cw; ++x) {
                if ((ls[x] & 0xFFu) > 128u && (lc[x] & 0xFFu) <= 128u) {
                    lm[x] = 0xFF000000u;
                }
            }
        }
    }

    // 彩色丝印后处理：
    // - 丝印层直接使用导入的原图（全彩 RGB，不做黑白化或反色）；
    // - 合成预览中，沉金露铜区域（含裸露金属勾线）显示金属金色；
    // - 若用户显式启用了「裸露基材绑定」（!copper && maskOpen），在 2D/3D 预览中呈现真实裸露 FR-4 基材，并将彩色丝印对应像素置透明；
    // - 其余区域直接显示原图色彩，且 imgCopper 中的阻焊下敷铜仍传递给 3D 预览生成 35μm 铜厚微起伏。
    if (colorSilk) {
        imgSilk = renderOrigin.format() == QImage::Format_ARGB32
            ? renderOrigin
            : renderOrigin.convertToFormat(QImage::Format_ARGB32);
        const QRgb metalRgb = metalEdgeColor.rgb();
        const QRgb bareRgb  = ImageProcessor::getCustomBareSubstrateColor().rgb();
        const int cw = qMin(imgComp.width(), renderOrigin.width());
        const int ch = qMin(imgComp.height(), renderOrigin.height());
        for (int y = 0; y < ch; ++y) {
            const QRgb* lineCopper = reinterpret_cast<const QRgb*>(imgCopper.constScanLine(y));
            const QRgb* lineMask   = reinterpret_cast<const QRgb*>(imgMask.constScanLine(y));
            const QRgb* lineSrc    = reinterpret_cast<const QRgb*>(renderOrigin.constScanLine(y));
            QRgb* lineSilk         = reinterpret_cast<QRgb*>(imgSilk.scanLine(y));
            QRgb* lineComp         = reinterpret_cast<QRgb*>(imgComp.scanLine(y));
            for (int x = 0; x < cw; ++x) {
                const bool cOn = (lineCopper[x] & 0xFFu) > 128u;
                const bool mOn = (lineMask[x] & 0xFFu) > 128u;
                if (cOn && mOn) {
                    lineComp[x] = metalRgb;
                } else if (!cOn && mOn) {
                    lineComp[x] = bareRgb;
                    lineSilk[x] = 0x00000000u; // 裸露基材区不覆盖彩色丝印油墨
                } else {
                    lineComp[x] = lineSrc[x];
                }
            }
        }
    }

    // 板框外形裁剪（圆角 + 钥匙链贯通孔/长条开槽 + 外置挂耳扩边 + 可选金属包边环）：
    // - 2D 合成图与四层生产图按实际外形裁剪与扩边（双面背面自动水平镜像对齐正面开孔/挂耳）；
    // - 3D 专用贴图不向板外/孔内填暗色背景，避免 GL_LINEAR 在圆角与孔边采样产生深色杂边。
    const BoardShapeConfig boardShape = currentBoardShape();
    const QSize artRenderSize = renderOrigin.size();
    const BoardShape::PixelGeometry shapePg = boardShape.isActive()
        ? BoardShape::resolvePixelGeometry(boardShape, artRenderSize, isBackSide)
        : BoardShape::PixelGeometry{};
    const QColor rawMaskCol = ImageProcessor::getSolderMaskColor(maskColorName);
    const QColor tabMaskColor(
        (40 * (255 - (isWhiteMask ? 250 : 205)) + rawMaskCol.red()   * (isWhiteMask ? 250 : 205)) / 255,
        (35 * (255 - (isWhiteMask ? 250 : 205)) + rawMaskCol.green() * (isWhiteMask ? 250 : 205)) / 255,
        (25 * (255 - (isWhiteMask ? 250 : 205)) + rawMaskCol.blue()  * (isWhiteMask ? 250 : 205)) / 255);
    const QColor previewCutoutBg(26, 26, 26);
    QImage imgComp3D = imgComp;
    if (boardShape.isActive()) {
        BoardShape::applyToRenderedLayers(
            boardShape, isBackSide, colorSilk, metalEdgeColor, previewCutoutBg,
            imgCopper, imgMask, imgSilk, imgBottom, imgComp, tabMaskColor);
        if (boardShape.holeExternalTab || (boardShape.holeEnabled && boardShape.holeMetalRing)) {
            BoardShape::stamp3DMetalRing(boardShape, isBackSide, metalEdgeColor, imgComp3D, artRenderSize, tabMaskColor);
        }
    }

    // 所有阶段先写入预览层；只有原图阶段才会复制到可导出的生产层。
    QMap<QString, QImage> renderedLayers;
    // 最终生产层尚未反色，白色分别表示铜存在与阻焊开窗。
    quint64 enigPixels = 0;
    quint64 enigTotal = 0;
    if (finishType.contains(QStringLiteral("沉金"))) {
        enigTotal = quint64(imgCopper.width()) * quint64(imgCopper.height());
        for (int y = 0; y < imgCopper.height(); ++y) {
            const QRgb* copper = reinterpret_cast<const QRgb*>(imgCopper.constScanLine(y));
            const QRgb* mask = reinterpret_cast<const QRgb*>(imgMask.constScanLine(y));
            for (int x = 0; x < imgCopper.width(); ++x)
                enigPixels += (qGray(copper[x]) > 128 && qGray(mask[x]) > 128);
        }
    }
    const QImage bottomForGen = doubleSided ? QImage() : imgBottom;
    m_layerGenerator.generateLayers(imgCopper, imgMask, imgSilk, bottomForGen, renderedLayers, colorSilk, isBackSide);

    // 若启用外置挂耳扩边，灯条坐标从原图画作区平移到扩展后画布坐标
    QVector<LEDStrip> paddedLedStrips = renderLedStrips;
    if (shapePg.holeExternalTab && (shapePg.padLeft != 0 || shapePg.padTop != 0)) {
        for (LEDStrip& s : paddedLedStrips) {
            s.start += QPoint(shapePg.padLeft, shapePg.padTop);
            s.end += QPoint(shapePg.padLeft, shapePg.padTop);
        }
    }

    // 透光艺术画模式：同步生成背面 2D 预览、干净的 3D 背面底图与清晰的正/背面透光贴图
    QImage frontLedGlow;
    if (!doubleSided) {
        buildBacklitBackPreview(
            imgBottom,
            imgCopper,
            paddedLedStrips,
            radVal,
            lightsEnabled,
            showOverlay,
            s_ledIntensity ? s_ledIntensity->value() : 200,
            maskColorName,
            m_backlitBackPreview,
            m_backlitBackPreview3D,
            frontLedGlow,
            m_backlitBackEmissive);
        if (boardShape.isActive()) {
            if (boardShape.holeExternalTab || (boardShape.holeEnabled && boardShape.holeMetalRing)) {
                BoardShape::stamp3DMetalRing(boardShape, true, metalEdgeColor, m_backlitBackPreview3D, artRenderSize, tabMaskColor);
            }
            BoardShape::applyToBacklitBackComposite(boardShape, metalEdgeColor, previewCutoutBg, m_backlitBackPreview, artRenderSize, tabMaskColor);
        }
    }

    // 叠加清晰透光与 2D 灯条标线（仅透光艺术画启用），尊重敷铜与底层透光遮挡规则
    if (lightsEnabled && !paddedLedStrips.isEmpty()) {
        m_ledLayoutEngine.renderCompositeWithLEDs(
            imgComp,
            paddedLedStrips,
            radVal,
            imgCopper,
            imgBottom,
            showOverlay,
            s_ledIntensity->value(),
            showOverlay
        );
        if (boardShape.isActive()) {
            BoardShape::clipCompositeCutoutOnly(boardShape, isBackSide, previewCutoutBg, imgComp, artRenderSize);
        }
    }

    // 写入对应面缓存（供 3D 预览、正/背面快速切换与 6 层导出使用）
    SideDocument& sideDoc = m_sides[sideIdx];
    sideDoc.origin = m_origin;
    sideDoc.previewComposite = imgComp;
    sideDoc.previewComposite3D = imgComp3D;
    sideDoc.rawCopper = imgCopper;
    sideDoc.rawMask = imgMask;
    sideDoc.rawSilk = imgSilk;
    sideDoc.rawBottom = imgBottom;
    sideDoc.ledGlowMap = frontLedGlow;
    sideDoc.previewLayers = renderedLayers;
    sideDoc.enigPixels = enigPixels;
    sideDoc.enigTotalPixels = enigTotal;
    sideDoc.enigAuthoritative = authoritative;
    if (authoritative && renderOrigin.size() == m_origin.size()) {
        sideDoc.exportLayers = renderedLayers;
        sideDoc.fullResolutionGeneration = generation;
    }

    m_3dDirty = true;

    if (!m_suppressPreviewUpdate) {
        if (finishType.contains(QStringLiteral("沉金"))) {
            m_enigPixels = enigPixels;
            m_enigTotalPixels = enigTotal;
            m_enigAuthoritative = authoritative;
            const double ratio = m_enigTotalPixels ? 100.0 * double(m_enigPixels) / double(m_enigTotalPixels) : 0.0;
            m_enigRatioLabel->setText(AppLang::tr("沉金比例为：%1%", "ENIG Ratio: %1%").arg(ratio, 0, 'f', 2));
        }

        m_previewComposite = imgComp;
        m_previewLayers = renderedLayers;
        if (m_previewMode == PreviewMode::Mode2D) {
            updateCompositePreview(current2DDisplayComposite());
        } else {
            sync3DPreview(false);
        }

        const QString kCopper = m_layerPreviewKeys.value(l_copper);
        const QString kMask   = m_layerPreviewKeys.value(l_mask);
        const QString kSilk   = m_layerPreviewKeys.value(l_silk);
        const QString kBottom = m_layerPreviewKeys.value(l_bottom);
        if (m_previewLayers.contains(kCopper)) updateLayerPreview(l_copper, m_previewLayers[kCopper], m_layerPreviewStates[l_copper]);
        if (m_previewLayers.contains(kMask))   updateLayerPreview(l_mask,   m_previewLayers[kMask],   m_layerPreviewStates[l_mask]);
        if (m_previewLayers.contains(kSilk))   updateLayerPreview(l_silk,   m_previewLayers[kSilk],   m_layerPreviewStates[l_silk]);
        if (!doubleSided && m_previewLayers.contains(kBottom)) {
            updateLayerPreview(l_bottom, m_previewLayers[kBottom], m_layerPreviewStates[l_bottom]);
        }
    }

    if (authoritative && renderOrigin.size() == m_origin.size()) {
        // 只在完整阶段更新导出层和参数文件，避免保存到过渡帧或频繁写磁盘。
        m_layers = renderedLayers;
        m_fullResolutionGeneration = generation;
        if (!m_isApplyingArgs && !m_suppressPreviewUpdate) syncArgsToJson();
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
    const QImage disp = current2DDisplayComposite();
    if (disp.isNull() || !l_composite || l_composite->size().isEmpty()) {
        m_previewPan = QPointF(0, 0);
        return;
    }

    const QSize labelSize = l_composite->size();
    const QSize imgSize = disp.size();
    const QRectF r = calcPreviewRect(labelSize, imgSize, m_previewZoom, QPointF(0, 0));

    const double maxPanX = qMax(0.0, (r.width() - labelSize.width()) * 0.5);
    const double maxPanY = qMax(0.0, (r.height() - labelSize.height()) * 0.5);
    m_previewPan.setX(qBound(-maxPanX, m_previewPan.x(), maxPanX));
    m_previewPan.setY(qBound(-maxPanY, m_previewPan.y(), maxPanY));
}

void MainWindow::updateCompositePreview(const QImage& img) {
    if (!m_origin.isNull() && m_previewStack && m_previewStack->currentWidget() == m_emptyPreviewPage) {
        updatePreviewEmptyState();
    }
    if (!l_composite || img.isNull() || l_composite->size().isEmpty()) return;

    clampPreviewPan();
    const QSize labelSize = l_composite->size();
    const QRectF targetRect = calcPreviewRect(labelSize, img.size(), m_previewZoom, m_previewPan);

    QPixmap canvas(labelSize);
    canvas.fill(QColor(26, 26, 26));

    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, m_previewSmooth);
    painter.drawImage(targetRect, img);
    if (!isViewing2DBacklitBack()) {
        paintRegionOverlay(painter, targetRect);
    }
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
    const bool backMirror = isDoubleSidedMode() && (activeSideIndex() == 1);
    const BoardShape::PixelGeometry pg = BoardShape::resolvePixelGeometry(currentBoardShape(), processedOrigin.size(), backMirror);
    const double cx = nx * double(pg.width > 0 ? pg.width : processedOrigin.width()) - double(pg.padLeft);
    const double cy = ny * double(pg.height > 0 ? pg.height : processedOrigin.height()) - double(pg.padTop);
    // 低分辨率预览中的鼠标位置仍要映射回原图坐标，供 LED 工程数据使用。
    const int x = qBound(
        0,
        static_cast<int>(std::floor(cx)),
        processedOrigin.width() - 1);
    const int y = qBound(
        0,
        static_cast<int>(std::floor(cy)),
        processedOrigin.height() - 1);
    imgPos = QPoint(x, y);
    return true;
}

void MainWindow::autoSuggestLEDs() {
    if (processedOrigin.isNull()) return;

    const int targetCount = s_autoSense->value();
    if (targetCount <= 0) {
        m_ledStrips.clear();
        refreshBacklightElectricalSummary();
        updateProcess();
        return;
    }

    if (check_lightEnable && !check_lightEnable->isChecked()) {
        check_lightEnable->setChecked(true);
    }

    const BacklightAssemblyConfig blCfg = currentBacklightAssembly();
    if (blCfg.enabled && blCfg.linkRadiusToStandoff && s_ledRad) {
        const int physRad = BacklightAssembly::computePhysicalLightRadiusPx(blCfg, currentBoardShape(), processedOrigin.size());
        QSignalBlocker b(s_ledRad);
        s_ledRad->setValue(qBound(s_ledRad->minimum(), physRad, s_ledRad->maximum()));
        updateSliderLabelText(s_ledRad);
    }

    m_ledStrips = m_ledLayoutEngine.autoSuggestForAssembly(
        processedOrigin,
        m_sides[0].rawBottom,
        m_sides[0].rawCopper,
        targetCount,
        s_ledRad->value(),
        currentBoardShape(),
        blCfg
    );

    refreshBacklightElectricalSummary();
    updateProcess();
}

BacklightAssemblyConfig MainWindow::currentBacklightAssembly() const {
    BacklightAssemblyConfig c;
    c.enabled = check_blAssemblyEnable && check_blAssemblyEnable->isChecked();
    c.showDriverBoardIn3D = !check_blShow3DDriver || check_blShow3DDriver->isChecked();
    c.linkRadiusToStandoff = !check_blLinkRadius || check_blLinkRadius->isChecked();
    if (combo_blStandoffSpec) c.standoffSpec = qBound(0, combo_blStandoffSpec->currentIndex(), 1);
    if (combo_blStandoffCount) c.standoffCount = (combo_blStandoffCount->currentIndex() == 1) ? 2 : 4;
    if (s_blStandoffHeight) c.standoffHeightMm = double(qBound(2, s_blStandoffHeight->value(), 10));
    if (combo_blDriverMaskColor) c.driverMaskColor = qBound(0, combo_blDriverMaskColor->currentIndex(), 6);
    if (combo_blLightSource) c.lightSourceMode = qBound(0, combo_blLightSource->currentIndex(), 2);
    if (combo_blSmdPackage) c.smdPackage = qBound(0, combo_blSmdPackage->currentIndex(), 2);
    c.allowFil26mm = !check_blFil26 || check_blFil26->isChecked();
    c.allowFil38mm = !check_blFil38 || check_blFil38->isChecked();
    c.allowFil53mm = !check_blFil53 || check_blFil53->isChecked();
    if (combo_blFixedColor) c.fixedCatalogColor = combo_blFixedColor->currentIndex() - 1;
    if (combo_blPowerMode) c.powerMode = qBound(0, combo_blPowerMode->currentIndex(), 1);
    if (combo_blChargerIc) c.chargerIc = qBound(0, combo_blChargerIc->currentIndex(), 2);
    if (combo_blBatteryConn) c.batteryConnector = qBound(0, combo_blBatteryConn->currentIndex(), 2);
    c.includeBatteryProtection = check_blBatProt && check_blBatProt->isChecked();
    if (combo_blControlMode) c.controlMode = qBound(0, combo_blControlMode->currentIndex(), 4);
    if (combo_blDimmerIc) c.dimmerIc = qBound(0, combo_blDimmerIc->currentIndex(), 2);
    if (combo_blPassivePkg) c.passivePackage = qBound(0, combo_blPassivePkg->currentIndex(), 2);
    if (combo_blUsbEdge) c.usbEdge = qBound(0, combo_blUsbEdge->currentIndex(), 3);
    if (s_blUsbPos) c.usbPosPct = qBound(15, s_blUsbPos->value(), 85);
    if (combo_blCtrlEdge) c.controlEdge = qBound(0, combo_blCtrlEdge->currentIndex(), 3);
    if (s_blCtrlPos) c.controlPosPct = qBound(15, s_blCtrlPos->value(), 85);
    if (combo_blPanelize) c.panelizeMode = qBound(0, combo_blPanelize->currentIndex(), 2);
    return c;
}

void MainWindow::applyBacklightAssemblyToUI(const BacklightAssemblyConfig& cfg) {
    const bool prevApplying = m_isApplyingArgs;
    m_isApplyingArgs = true;
    auto setCombo = [](QComboBox* c, int idx) {
        if (!c) return;
        QSignalBlocker b(c);
        c->setCurrentIndex(qBound(0, idx, qMax(0, c->count() - 1)));
    };
    auto setChk = [](QCheckBox* c, bool v) {
        if (!c) return;
        QSignalBlocker b(c);
        c->setChecked(v);
    };
    auto setSl = [this](QSlider* s, int v) {
        if (!s) return;
        QSignalBlocker b(s);
        s->setValue(qBound(s->minimum(), v, s->maximum()));
        updateSliderLabelText(s);
    };

    if (check_blAssemblyEnable) check_blAssemblyEnable->setChecked(cfg.enabled);
    setChk(check_blShow3DDriver, cfg.showDriverBoardIn3D);
    setChk(check_blLinkRadius, cfg.linkRadiusToStandoff);
    setCombo(combo_blStandoffSpec, cfg.standoffSpec);
    setCombo(combo_blStandoffCount, cfg.standoffCount == 2 ? 1 : 0);
    setSl(s_blStandoffHeight, int(std::round(cfg.standoffHeightMm)));
    setCombo(combo_blDriverMaskColor, cfg.driverMaskColor);
    setCombo(combo_blLightSource, cfg.lightSourceMode);
    setCombo(combo_blSmdPackage, cfg.smdPackage);
    setChk(check_blFil26, cfg.allowFil26mm);
    setChk(check_blFil38, cfg.allowFil38mm);
    setChk(check_blFil53, cfg.allowFil53mm);
    setCombo(combo_blFixedColor, cfg.fixedCatalogColor + 1);
    setCombo(combo_blPowerMode, cfg.powerMode);
    setCombo(combo_blChargerIc, cfg.chargerIc);
    setCombo(combo_blBatteryConn, cfg.batteryConnector);
    setChk(check_blBatProt, cfg.includeBatteryProtection);
    setCombo(combo_blControlMode, cfg.controlMode);
    setCombo(combo_blDimmerIc, cfg.dimmerIc);
    setCombo(combo_blPassivePkg, cfg.passivePackage);
    setCombo(combo_blUsbEdge, cfg.usbEdge);
    setSl(s_blUsbPos, cfg.usbPosPct);
    setCombo(combo_blCtrlEdge, cfg.controlEdge);
    setSl(s_blCtrlPos, cfg.controlPosPct);
    setCombo(combo_blPanelize, cfg.panelizeMode);

    m_isApplyingArgs = prevApplying;
    updateBacklightAssemblyControlState();
    refreshBacklightElectricalSummary();
}

void MainWindow::updateBacklightAssemblyControlState() {
    const BacklightAssemblyConfig cfg = currentBacklightAssembly();
    const bool isSmd = (cfg.lightSourceMode == BacklightAssemblyConfig::SmdPoint);
    const bool isFil = (cfg.lightSourceMode == BacklightAssemblyConfig::DiscreteFilament);
    const bool isBat = (cfg.powerMode == BacklightAssemblyConfig::BatteryLiPo);
    const bool hasCtrl = (cfg.controlMode != BacklightAssemblyConfig::AlwaysOn);
    const bool hasDimIc = (cfg.controlMode >= BacklightAssemblyConfig::TactileDimmer);

    if (m_blSmdPkgLabel) m_blSmdPkgLabel->setVisible(isSmd);
    if (combo_blSmdPackage) combo_blSmdPackage->setVisible(isSmd);
    if (m_blFilamentRow) m_blFilamentRow->setVisible(isFil);
    if (m_blBatteryPanel) m_blBatteryPanel->setVisible(isBat);
    if (m_blDimmerPanel) m_blDimmerPanel->setVisible(hasDimIc);
    if (m_blCtrlPosPanel) m_blCtrlPosPanel->setVisible(hasCtrl);

    if (m_lightLegacyAutoRow) m_lightLegacyAutoRow->setVisible(!cfg.enabled);
    if (m_lightManagedHintLabel) m_lightManagedHintLabel->setVisible(cfg.enabled);

    const int targetMax = (cfg.enabled && isSmd) ? 24 : 10;
    if (s_autoSense) {
        if (s_autoSense->maximum() != targetMax) {
            QSignalBlocker b(s_autoSense);
            s_autoSense->setMaximum(targetMax);
            if (s_autoSense->value() > targetMax) s_autoSense->setValue(targetMax);
            updateSliderLabelText(s_autoSense);
        }
    }
    if (s_blLedCount) {
        if (s_blLedCount->maximum() != targetMax) {
            QSignalBlocker b(s_blLedCount);
            s_blLedCount->setMaximum(targetMax);
            if (s_blLedCount->value() > targetMax) s_blLedCount->setValue(targetMax);
            updateSliderLabelText(s_blLedCount);
        }
        if (s_autoSense && s_autoSense->value() > 0 && s_blLedCount->value() != s_autoSense->value()) {
            QSignalBlocker b(s_blLedCount);
            s_blLedCount->setValue(qBound(s_blLedCount->minimum(), s_autoSense->value(), s_blLedCount->maximum()));
            updateSliderLabelText(s_blLedCount);
        }
    }
}

void MainWindow::refreshBacklightElectricalSummary() {
    if (!m_blSummaryLabel) return;
    const BacklightAssemblyConfig cfg = currentBacklightAssembly();
    const QSize artSz = !m_sides[0].origin.isNull() ? m_sides[0].origin.size() : m_origin.size();
    const BoardShapeConfig shape = currentBoardShape();
    BacklightAssembly::ElectricalSummary sum = BacklightAssembly::computeElectricalSummary(
        cfg, shape, artSz, m_ledStrips);
    if (cfg.enabled && cfg.lightSourceMode == BacklightAssemblyConfig::DiscreteFilament
        && m_ledStrips.isEmpty() && !artSz.isEmpty()) {
        const QSizeF phys = BacklightAssembly::resolveBoardPhysicalMm(shape, artSz);
        int minFil = 999;
        if (cfg.allowFil26mm) minFil = qMin(minFil, 26);
        if (cfg.allowFil38mm) minFil = qMin(minFil, 38);
        if (cfg.allowFil53mm) minFil = qMin(minFil, 53);
        if (minFil < 999 && double(minFil) + 4.0 > std::hypot(phys.width(), phys.height())) {
            sum.warnings.append(AppLang::tr(
                "当前板框尺寸 %1×%2mm 小于已勾选的最短灯丝规格（%3mm），请改用贴片 LED 或增大板框尺寸。",
                "Board size %1x%2mm is too small for the shortest selected filament (%3mm). Use SMD LEDs or enlarge board.")
                .arg(phys.width(), 0, 'f', 1).arg(phys.height(), 0, 'f', 1).arg(minFil));
        }
    }
    QString text = AppLang::isEnglish() ? sum.summaryTextEn : sum.summaryTextZh;
    if (!sum.warnings.isEmpty()) {
        text += QStringLiteral("\n⚠ ") + sum.warnings.join(QStringLiteral("\n⚠ "));
        m_blSummaryLabel->setStyleSheet(QStringLiteral(
            "QLabel { color: #F0C36D; background-color: #2B2418; border: 1px solid #6B5227; border-radius: 6px; padding: 6px 8px; font-size: 11px; }"));
    } else {
        m_blSummaryLabel->setStyleSheet(QStringLiteral(
            "QLabel { color: #DCDCDC; background-color: #232323; border: 1px solid #3D3D3D; border-radius: 6px; padding: 6px 8px; font-size: 11px; }"));
    }
    m_blSummaryLabel->setText(text);
}

void MainWindow::openBacklightSimDialog() {
    if (m_origin.isNull()) {
        if (!m_automationSuppressDialogs) {
            QMessageBox::information(this, AppLang::tr("提示", "Notice"),
                                     AppLang::tr("请先导入一张图片后再打开背光驱动电路仿真。",
                                                 "Please import an image before opening the backlight circuit simulator."));
        }
        return;
    }
    const BacklightAssemblyConfig cfg = currentBacklightAssembly();
    const BoardShapeConfig shape = currentBoardShape();
    const QSize artSz = !m_sides[0].origin.isNull() ? m_sides[0].origin.size() : m_origin.size();
    const QImage bottomMask = !m_sides[0].rawBottom.isNull()
        ? m_sides[0].rawBottom
        : m_layers.value(QStringLiteral("Bottom_Mask"));
    const QImage copperMask = !m_sides[0].rawCopper.isNull()
        ? m_sides[0].rawCopper
        : m_layers.value(QStringLiteral("Top_Copper"));

    const BacklightCircuit::CircuitDesign design = BacklightCircuit::generateDesign(
        cfg, shape, artSz, m_ledStrips);

    if (m_backlightSimDialog) {
        m_backlightSimDialog->close();
        m_backlightSimDialog->deleteLater();
        m_backlightSimDialog = nullptr;
    }
    auto* dlg = new BacklightSimDialog(
        design, bottomMask, copperMask, shape, m_ledStrips,
        QStringLiteral("Backlight_Driver"), this);
    if (!m_blEdaTask.livePcbComponents.isEmpty()) {
        dlg->setInitialEdaSync(m_blEdaTask.exePath, m_blEdaTask.sessionId,
                               m_blEdaTask.projectName, m_blEdaTask.livePcbComponents);
    }
    dlg->setAttribute(Qt::WA_DeleteOnClose, true);
    m_backlightSimDialog = dlg;
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

QJsonObject MainWindow::buildBacklightAssemblyStateJson() const {
    const BacklightAssemblyConfig cfg = currentBacklightAssembly();
    const BoardShapeConfig shape = currentBoardShape();
    const QSize artSz = !m_sides[0].origin.isNull() ? m_sides[0].origin.size() : m_origin.size();
    const QSizeF physMm = BacklightAssembly::resolveBoardPhysicalMm(shape, artSz);
    const QVector<QPointF> standoffs = BacklightAssembly::computeStandoffPositionsNorm(cfg, shape, artSz);
    const BacklightAssembly::ElectricalSummary sum = BacklightAssembly::computeElectricalSummary(cfg, shape, artSz, m_ledStrips);

    QJsonArray soArr;
    for (const QPointF& sn : standoffs) {
        soArr.append(QJsonObject{
            {"nx", sn.x()}, {"ny", sn.y()},
            {"xMm", std::round(sn.x() * physMm.width() * 100.0) / 100.0},
            {"yMm", std::round(sn.y() * physMm.height() * 100.0) / 100.0},
            {"holeDiaMm", BacklightAssembly::standoffHoleDiameterMm(cfg.standoffSpec)},
            {"outerDiaMm", BacklightAssembly::standoffOuterDiameterMm(cfg.standoffSpec)}
        });
    }

    QJsonArray ledArr;
    const double invW = 1.0 / double(qMax(1, artSz.width()));
    const double invH = 1.0 / double(qMax(1, artSz.height()));
    for (const LEDStrip& s : m_ledStrips) {
        const double cx = 0.5 * (double(s.start.x()) + double(s.end.x())) * invW;
        const double cy = 0.5 * (double(s.start.y()) + double(s.end.y())) * invH;
        const int cid = (s.catalogColorId >= 0) ? s.catalogColorId : BacklightAssembly::matchCatalogColor(s.color);
        const auto cinfo = BacklightAssembly::catalogColorInfo(cid);
        ledArr.append(QJsonObject{
            {"isPoint", s.isPoint},
            {"smdPackage", BacklightAssembly::smdPackageInfo(s.smdPackage).name},
            {"filamentLengthMm", s.filamentLengthMm},
            {"catalogColorId", cid},
            {"catalogColorName", cinfo.nameZh},
            {"xMm", std::round(cx * physMm.width() * 100.0) / 100.0},
            {"yMm", std::round(cy * physMm.height() * 100.0) / 100.0},
            {"startX", s.start.x()}, {"startY", s.start.y()},
            {"endX", s.end.x()}, {"endY", s.end.y()},
            {"rgb", QJsonArray{s.color.red(), s.color.green(), s.color.blue()}}
        });
    }

    return QJsonObject{
        {"config", cfg.toJson()},
        {"boardPhysicalMm", QJsonObject{{"width", physMm.width()}, {"height", physMm.height()}}},
        {"renderedIn3D", m_pcb3dWidget && m_pcb3dWidget->isBacklightAssemblyRendered()},
        {"standoffs", soArr},
        {"leds", ledArr},
        {"electrical", sum.toJson()}
    };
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

void MainWindow::setPreviewDropHighlight(bool active) {
    if (l_composite) {
        l_composite->setStyleSheet(active
            ? QStringLiteral("QLabel { background-color: #232323; border: 2px dashed #3da9fc; border-radius: 10px; }")
            : QStringLiteral("QLabel { background-color: #232323; border-radius: 10px; }"));
    }
    if (m_emptyPreviewPage) {
        if (QFrame *card = m_emptyPreviewPage->findChild<QFrame*>(QStringLiteral("previewEmptyCard"))) {
            card->setStyleSheet(active
                ? QStringLiteral("QFrame#previewEmptyCard { background-color: #2D323A; border: 2px dashed #3da9fc; border-radius: 10px; }")
                : QStringLiteral("QFrame#previewEmptyCard { background-color: #2A2A2A; border: 1px dashed #4A4A4A; border-radius: 10px; }"));
        }
    }
    if (m_previewStack) {
        m_previewStack->setStyleSheet(active
            ? QStringLiteral("QStackedWidget#previewStack { border: 2px dashed #3da9fc; border-radius: 10px; }")
            : QString());
    }
}

bool MainWindow::eventFilter(QObject *obj, QEvent *event) {
    if (obj == m_previewStack || obj == l_composite || obj == m_pcb3dWidget || obj == m_emptyPreviewPage) {
        const QEvent::Type et = event->type();
        if (et == QEvent::DragEnter || et == QEvent::DragMove) {
            auto *de = static_cast<QDropEvent*>(event);
            QString dropPath;
            const DropFileKind kind = QApplication::activeModalWidget()
                ? DropFileKind::Invalid
                : classifyDroppedMime(de->mimeData(), dropPath);
            if (kind == DropFileKind::Invalid) {
                setPreviewDropHighlight(false);
                de->ignore();
            } else {
                setPreviewDropHighlight(true);
                de->acceptProposedAction();
            }
            return true;
        }
        if (et == QEvent::DragLeave) {
            setPreviewDropHighlight(false);
            event->accept();
            return true;
        }
        if (et == QEvent::Drop) {
            setPreviewDropHighlight(false);
            auto *de = static_cast<QDropEvent*>(event);
            QString dropPath;
            const DropFileKind kind = QApplication::activeModalWidget()
                ? DropFileKind::Invalid
                : classifyDroppedMime(de->mimeData(), dropPath);
            if (kind == DropFileKind::Invalid) {
                de->ignore();
                return true;
            }
            de->acceptProposedAction();
            if (kind == DropFileKind::Project) {
                QTimer::singleShot(0, this, [this, dropPath]() {
                    if (!importProjectFromBlg(dropPath)) {
                        QMessageBox::warning(
                            this,
                            AppLang::tr("导入失败", "Import Failed"),
                            AppLang::tr("无法导入工程，请确认 .pcblg 文件有效。",
                                        "Unable to import project. Please verify the .pcblg file."));
                    }
                });
            } else if (kind == DropFileKind::Image) {
                QTimer::singleShot(0, this, [this, dropPath]() {
                    loadAndProcessWithInitialImage(dropPath);
                });
            }
            return true;
        }
    }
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
            if (!gb->isEnabled()) return false;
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
        const QImage active2D = current2DDisplayComposite();
        if (event->type() == QEvent::Wheel) {
            QWheelEvent *we = static_cast<QWheelEvent*>(event);
            const int delta = we->angleDelta().y();
            if (delta == 0 || active2D.isNull()) return true;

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
            const QRectF oldRect = calcPreviewRect(l_composite->size(), active2D.size(), oldZoom, m_previewPan);

            m_previewZoom = newZoom;

            if (oldRect.contains(QPointF(cursorPos))) {
                const double u = (cursorPos.x() - oldRect.left()) / oldRect.width();
                const double v = (cursorPos.y() - oldRect.top()) / oldRect.height();
                const QRectF newRect = calcPreviewRect(l_composite->size(), active2D.size(), m_previewZoom, m_previewPan);
                const QPointF mapped(newRect.left() + u * newRect.width(), newRect.top() + v * newRect.height());
                m_previewPan += QPointF(cursorPos.x() - mapped.x(), cursorPos.y() - mapped.y());
            }

            clampPreviewPan();
            updateCompositePreview(active2D);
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
                // 双面艺术画不使用灯光；透光艺术画查看 2D 背面时不触发正面布灯
                if (isDoubleSidedMode() || isViewing2DBacklitBack()) {
                    return true;
                }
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
            updateCompositePreview(active2D);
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
    loadAndProcessWithInitialImage(QString());
}

void MainWindow::loadAndProcessWithInitialImage(const QString& initialFrontPath) {
    openBoardCropDialog(/*forceDoubleSided=*/false, activeSideIndex(),
                        /*preserveBackControls=*/initialFrontPath.isEmpty(), initialFrontPath);
}

bool MainWindow::openBoardCropDialog(bool forceDoubleSided, int initialActiveSide, bool preserveBackControls,
                                     const QString& initialFrontPath) {
    BoardImportDialog::InitialState init;
    init.isDoubleSided = forceDoubleSided || (m_artMode == ArtMode::DoubleSided);
    init.isColorSilk = (m_silkMode == SilkMode::Color);
    init.starterLocked = isTutorialBasicModeLocked();
    init.maxImportPixels = getMaxImportPixels();
    init.initialActiveSide = (init.isDoubleSided && initialActiveSide == 1) ? 1 : 0;

    // 当已有图片且并非拖入全新正面图时，预填充当前工程的原图/裁剪/板框状态，且全程不锁定
    if (initialFrontPath.isEmpty() && !m_sides[0].origin.isNull()) {
        const BoardShapeConfig shape = currentBoardShape();
        const QSizeF physMm = BacklightAssembly::resolveBoardPhysicalMm(shape, m_sides[0].origin.size());
        init.hasInitialBoardState = true;
        init.initialFrontPath = m_sides[0].originalSourcePath;
        init.fallbackFrontImage = m_sides[0].origin;
        init.initialFrontZoom = m_sides[0].cropZoom;
        init.initialFrontPanNorm = m_sides[0].cropPanNorm;
        if (!m_sides[1].origin.isNull()) {
            init.initialBackPath = m_sides[1].originalSourcePath;
            init.fallbackBackImage = m_sides[1].origin;
            init.initialBackZoom = m_sides[1].cropZoom;
            init.initialBackPanNorm = m_sides[1].cropPanNorm;
        }
        init.initialWidthMm = physMm.width();
        init.initialHeightMm = physMm.height();
        init.initialCornerRadiusPct = s_cornerRadius ? s_cornerRadius->value() : 0;
        init.initialCustomOutlineNorm = m_boardCustomOutlineNorm;
        init.initialDxfPath = m_boardDxfPath;
    }

    BoardImportDialog dlg(init, this);
    if (!initialFrontPath.isEmpty()) {
        dlg.setFrontImagePath(initialFrontPath);
    }
    if (dlg.exec() != QDialog::Accepted) return false;

    const BoardImportDialog::Result res = dlg.resultData();
    if (!res.accepted || res.croppedFront.isNull()) return false;

    const ArtMode chosenArt = res.isDoubleSided ? ArtMode::DoubleSided : ArtMode::Backlit;
    const SilkMode chosenSilk = res.isColorSilk ? SilkMode::Color : SilkMode::Normal;
    const bool hadBackBefore = !m_sides[1].origin.isNull();
    if (!m_sides[0].origin.isNull()) {
        saveActiveSideFromUI();
    }

    // 先应用丝印工艺模式、板框真实尺寸、圆角与可选自定义轮廓
    m_isApplyingArgs = true;
    if (chosenSilk == SilkMode::Color && m_silkMode != SilkMode::Color && combo_surfaceFinish) {
        m_savedNormalFinishIndex = combo_surfaceFinish->currentIndex();
    }
    m_silkMode = chosenSilk;
    if (m_silkMode == SilkMode::Normal && combo_surfaceFinish
        && m_savedNormalFinishIndex >= 0 && m_savedNormalFinishIndex < combo_surfaceFinish->count()) {
        QSignalBlocker b(combo_surfaceFinish);
        combo_surfaceFinish->setCurrentIndex(m_savedNormalFinishIndex);
    }
    m_artMode = chosenArt;
    m_previewSide = BoardSide::Front;
    m_boardPhysicalWidthMm = res.widthMm;
    m_boardPhysicalHeightMm = res.heightMm;
    m_boardCustomOutlineNorm = res.customOutlineNorm;
    m_boardDxfPath = res.dxfPath;
    if (s_cornerRadius) {
        QSignalBlocker b(s_cornerRadius);
        s_cornerRadius->setValue(qBound(s_cornerRadius->minimum(), res.cornerRadiusPct, s_cornerRadius->maximum()));
        updateSliderLabelText(s_cornerRadius);
    }
    m_isApplyingArgs = false;
    updateModeUIState();

    // 记录未裁剪原图路径与本次缩放/平移，方便后续随时再次进入裁剪窗口无损微调
    if (!res.frontSourcePath.isEmpty()) m_sides[0].originalSourcePath = res.frontSourcePath;
    else if (!initialFrontPath.isEmpty()) m_sides[0].originalSourcePath = initialFrontPath;
    m_sides[0].cropZoom = res.frontZoom;
    m_sides[0].cropPanNorm = res.frontPanNorm;
    if (chosenArt == ArtMode::DoubleSided) {
        if (!res.backSourcePath.isEmpty()) m_sides[1].originalSourcePath = res.backSourcePath;
        m_sides[1].cropZoom = res.backZoom;
        m_sides[1].cropPanNorm = res.backPanNorm;
    }

    initTempWorkspace();
    const QString cropStageDir = QDir(m_tempDirPath).filePath(QStringLiteral("import_crop"));
    QDir().mkpath(cropStageDir);
    const QString frontBase = Eprj3Exporter::sanitizeProjectName(QFileInfo(m_sides[0].originalSourcePath).completeBaseName());
    const QString frontFile = QDir(cropStageDir).filePath(
        (frontBase.isEmpty() ? QStringLiteral("source_front") : frontBase)
        + QStringLiteral("_") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8) + QStringLiteral(".png"));
    if (!res.croppedFront.save(frontFile, "PNG")) {
        QMessageBox::warning(this, AppLang::tr("导入失败", "Import Failed"),
                             AppLang::tr("无法写入裁剪后的正面临时图片。", "Failed to save cropped front image."));
        QDir(cropStageDir).removeRecursively();
        return false;
    }

    bool ok = false;
    if (chosenArt == ArtMode::DoubleSided && !res.croppedBack.isNull()) {
        const QString backFile = QDir(cropStageDir).filePath(
            QStringLiteral("source_back_") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8) + QStringLiteral(".png"));
        if (!res.croppedBack.save(backFile, "PNG")) {
            QMessageBox::warning(this, AppLang::tr("导入失败", "Import Failed"),
                                 AppLang::tr("无法写入裁剪后的背面临时图片。", "Failed to save cropped back image."));
            QDir(cropStageDir).removeRecursively();
            return false;
        }
        ok = loadDoubleSidedImages(frontFile, backFile, preserveBackControls && hadBackBefore);
    } else {
        ok = loadImageFromPath(frontFile, false);
    }
    QDir(cropStageDir).removeRecursively();
    return ok;
}

void MainWindow::saveProject() {
    if (m_sides[0].origin.isNull() && m_origin.isNull()) {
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
    // R8：换图/重开工程时先释放上一张图的基础层缓存，降低新旧图像同时驻留的峰值内存。
    m_imageProcessor.releaseBaseCache();
    // 根据二进制头判断真实格式，防止因错误后缀引起的误导
    QString actualExt = detectImageExtensionFromContent(filePath);
    QString providedExt = QFileInfo(filePath).suffix().toLower();
    if (!actualExt.isEmpty() && !providedExt.isEmpty() && actualExt != providedExt && !m_automationSuppressDialogs) {
        QMessageBox::warning(this, "Warning",
            QString("[Warning] 此图片格式应为.%1而非.%2\n本程序兼容，但请修改").arg(actualExt).arg(providedExt));
    }

    initTempWorkspace();

    QString sourcePath = filePath;
    if (!alreadyInTemp) {
        QString ext = actualExt.isEmpty() ? providedExt : actualExt;
        if (ext.isEmpty()) ext = QStringLiteral("png");

        const QString tempImageTarget = QDir(m_tempDirPath).filePath(QString("source.%1").arg(ext));
        m_sides[0].tempImagePath.clear();
        cleanupTempImages(tempImageTarget);

        removeFileForcing(tempImageTarget);
        if (!QFile::copy(filePath, tempImageTarget)) {
            if (!m_automationSuppressDialogs)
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
            if (!m_automationSuppressDialogs)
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
                const QString notice = QString("图片像素数过大（%1 x %2 = %3），已自动按比例缩放到低于 %4 像素后导入。\n如需完整分辨率，请先在外部软件缩小图片。")
                    .arg(srcSize.width())
                    .arg(srcSize.height())
                    .arg(srcPixels)
                    .arg(maxPixels);
                if (m_automationSuppressDialogs) statusBar()->showMessage(notice, 8000);
                else QMessageBox::information(this, "提示", notice);
            }
        }
    }

    QImage loaded = reader.read();
    if (loaded.isNull()) {
        if (!m_automationSuppressDialogs)
            QMessageBox::warning(this, "加载失败", QString("无法读取图片文件：%1").arg(reader.errorString()));
        return false;
    }

    // 若当前编辑背面且通过外部路径重载了正面，先切回正面
    if (isDoubleSidedMode() && m_previewSide == BoardSide::Back && !alreadyInTemp) {
        saveActiveSideFromUI();
        m_previewSide = BoardSide::Front;
        loadActiveSideToUI();
    }

    cancelRegionGesture(); m_sliderBefore.reset(); m_historySlider.clear();
    const bool preserveRegions = alreadyInTemp && loaded.size() == m_origin.size();
    const bool changedRegionSize = alreadyInTemp && !preserveRegions && !m_regions.items.isEmpty();
    if (preserveRegions) { m_regions.clearHistory(); ++m_regions.revision; }
    else m_regions.clear(loaded.size());
    m_origin = loaded.convertToFormat(QImage::Format_RGB32);
    // 小图（<20 万像素）不会走 GPU 路径，加载后回收上一张大图留下的显存缓冲。
    if (qint64(m_origin.width()) * m_origin.height() < 200000)
        GpuRenderBackend::instance().releaseCaches();
    updatePreviewEmptyState();
    if (changedRegionSize && !m_automationSuppressDialogs)
        QMessageBox::information(this, AppLang::tr("区域已清空", "Regions Cleared"), AppLang::tr("图片尺寸改变，已清空区域与局部调整。", "Image size changed; regions and local overrides have been cleared."));
    // 源图更换后立即作废旧缩放缓存，避免残留上一张图的预览输入导致串图。
    m_cachedRenderOrigin = QImage();
    m_cachedRenderOriginSourceKey = 0;
    m_tempImagePath = sourcePath;
    m_previewZoom = 1.0;
    m_previewPan = QPointF(0, 0);
    m_isPanningPreview = false;
    btn_export->setEnabled(true);
    if (btn_exportEprj3) btn_exportEprj3->setEnabled(true);
    if (m_btnEditCrop) m_btnEditCrop->setEnabled(true);
    if (m_editCropAction) m_editCropAction->setEnabled(true);
    if (action_exportLayers) action_exportLayers->setEnabled(true);
    if (action_exportEprj3) action_exportEprj3->setEnabled(true);
    // 若直接通过外部路径加载（如 MCP project_open），记录原图路径以便后续进入裁剪窗无损调整
    if (!alreadyInTemp && !filePath.contains(QStringLiteral("import_crop"))) {
        const int curIdx = activeSideIndex();
        m_sides[curIdx].originalSourcePath = filePath;
        m_sides[curIdx].cropZoom = 1.0;
        m_sides[curIdx].cropPanNorm = QPointF(0.0, 0.0);
    }
    m_tempImageMTimeMs = fileStampMs(QFileInfo(m_tempImagePath));
    m_tempImageSize = QFileInfo(m_tempImagePath).size();
    m_ledStrips.clear();

    // 同步至当前活跃面文档
    const int idx = activeSideIndex();
    m_sides[idx].origin = m_origin;
    m_sides[idx].tempImagePath = m_tempImagePath;
    m_sides[idx].tempImageMTimeMs = m_tempImageMTimeMs;
    m_sides[idx].tempImageSize = m_tempImageSize;
    m_sides[idx].regions = m_regions;
    m_sides[idx].previewZoom = 1.0;
    m_sides[idx].previewPan = QPointF(0, 0);

    updateModeUIState();
    updateSlotLengthRange();
    if (!m_isApplyingArgs && combo_holePreset && combo_holePreset->currentIndex() != BoardShapeConfig::Custom) {
        updateBoardShapePresetCoords();
    }
    updateProcess();
    syncArgsToJson();
    return true;
}

bool MainWindow::loadBackImageFromPath(const QString& filePath, bool alreadyInTemp, bool triggerRender) {
    if (filePath.isEmpty()) return false;

    QString actualExt = detectImageExtensionFromContent(filePath);
    QString providedExt = QFileInfo(filePath).suffix().toLower();
    initTempWorkspace();

    QString sourcePath = filePath;
    if (!alreadyInTemp) {
        QString ext = actualExt.isEmpty() ? providedExt : actualExt;
        if (ext.isEmpty()) ext = QStringLiteral("png");
        const QString tempBackTarget = QDir(m_tempDirPath).filePath(QString("source_back.%1").arg(ext));
        m_sides[1].tempImagePath.clear();
        cleanupTempImages(tempBackTarget);

        removeFileForcing(tempBackTarget);
        if (!QFile::copy(filePath, tempBackTarget)) {
            if (!m_automationSuppressDialogs)
                QMessageBox::warning(this, AppLang::tr("加载失败", "Load Failed"),
                                     AppLang::tr("复制背面图片到 temp 目录失败。", "Failed to copy back image to temp directory."));
            return false;
        }
        sourcePath = tempBackTarget;
    }

    QImageReader reader(sourcePath);
    reader.setAutoTransform(true);
    if (!reader.canRead() && !actualExt.isEmpty()) {
        QByteArray fmt = actualExt.toLatin1();
        if (fmt == "jpg") fmt = "jpeg";
        reader.setFormat(fmt);
    }
    if (!reader.canRead()) {
        if (!m_automationSuppressDialogs)
            QMessageBox::warning(this, AppLang::tr("加载失败", "Load Failed"),
                                 AppLang::tr("无法读取背面图片文件：%1", "Unable to read back image: %1").arg(reader.errorString()));
        return false;
    }

    const QSize srcSize = reader.size();
    if (srcSize.isValid() && !srcSize.isEmpty()) {
        const qint64 maxPixels = getMaxImportPixels();
        const qint64 srcPixels = static_cast<qint64>(srcSize.width()) * static_cast<qint64>(srcSize.height());
        if (srcPixels >= maxPixels) {
            const QSize targetSize = scaleDownToPixelLimit(srcSize, maxPixels);
            if (targetSize.isValid() && !targetSize.isEmpty() && targetSize != srcSize) {
                reader.setScaledSize(targetSize);
            }
        }
    }

    QImage loaded = reader.read();
    if (loaded.isNull()) {
        if (!m_automationSuppressDialogs)
            QMessageBox::warning(this, AppLang::tr("加载失败", "Load Failed"),
                                 AppLang::tr("无法读取背面图片文件：%1", "Unable to read back image: %1").arg(reader.errorString()));
        return false;
    }
    loaded = loaded.convertToFormat(QImage::Format_RGB32);

    // 若正面图已加载且尺寸不同，对齐到正面尺寸以确保 6 层图纸与 3D 板体 1:1 对齐
    if (!m_sides[0].origin.isNull() && loaded.size() != m_sides[0].origin.size()) {
        loaded = loaded.scaled(m_sides[0].origin.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                       .convertToFormat(QImage::Format_RGB32);
    }

    SideDocument& backDoc = m_sides[1];
    const bool preserveRegions = alreadyInTemp && loaded.size() == backDoc.origin.size();
    if (preserveRegions) {
        backDoc.regions.clearHistory();
        ++backDoc.regions.revision;
    } else {
        backDoc.regions.clear(loaded.size());
    }
    backDoc.origin = loaded;
    backDoc.tempImagePath = sourcePath;
    if (!alreadyInTemp && !filePath.contains(QStringLiteral("import_crop"))) {
        backDoc.originalSourcePath = filePath;
        backDoc.cropZoom = 1.0;
        backDoc.cropPanNorm = QPointF(0.0, 0.0);
    }
    backDoc.tempImageMTimeMs = fileStampMs(QFileInfo(sourcePath));
    backDoc.tempImageSize = QFileInfo(sourcePath).size();
    backDoc.rawCopper = QImage();
    backDoc.previewComposite = QImage();
    backDoc.previewComposite3D = QImage();
    backDoc.exportLayers.clear();
    backDoc.previewZoom = 1.0;
    backDoc.previewPan = QPointF(0, 0);

    if (isDoubleSidedMode() && m_previewSide == BoardSide::Back) {
        cancelRegionGesture();
        m_sliderBefore.reset();
        m_historySlider.clear();
        m_origin = backDoc.origin;
        updatePreviewEmptyState();
        processedOrigin = m_origin;
        m_cachedRenderOrigin = QImage();
        m_cachedRenderOriginSourceKey = 0;
        m_tempImagePath = backDoc.tempImagePath;
        m_tempImageMTimeMs = backDoc.tempImageMTimeMs;
        m_tempImageSize = backDoc.tempImageSize;
        m_regions = backDoc.regions;
        m_previewZoom = 1.0;
        m_previewPan = QPointF(0, 0);
    }

    if (triggerRender) {
        if (isDoubleSidedMode() && m_previewSide == BoardSide::Back) {
            updateProcess();
        } else {
            renderInactiveSideIfNeeded();
            m_3dDirty = true;
            if (m_previewMode == PreviewMode::Mode3D) sync3DPreview(true);
            syncArgsToJson();
        }
    }
    return true;
}

bool MainWindow::loadDoubleSidedImages(const QString& frontPath, const QString& backPath, bool preserveBackControls) {
    if (frontPath.isEmpty() || backPath.isEmpty()) return false;
    if (!preserveBackControls) {
        // 新建双面工程时复位背面独立控制参数到默认（避免串入上次工程参数）；平时调整裁剪则保留已调好的背面参数
        m_sides[1].controls = SideControlState();
    }
    m_sides[1].regions = Regions::Model();
    m_sides[1].rawCopper = QImage();
    m_sides[1].previewComposite = QImage();
    m_sides[1].previewComposite3D = QImage();
    m_sides[1].exportLayers.clear();

    m_artMode = ArtMode::DoubleSided;
    m_previewSide = BoardSide::Front;
    updateModeUIState();

    // 1. 加载正面（先抑制 3D 刷新，等两面都加载完成一起更新）
    if (!loadImageFromPath(frontPath, false)) return false;
    saveActiveSideFromUI();

    // 2. 加载背面并立即全分辨率渲染背面
    if (!loadBackImageFromPath(backPath, false, false)) return false;
    renderInactiveSideIfNeeded();

    m_3dDirty = true;
    if (m_previewMode == PreviewMode::Mode3D) sync3DPreview(true);
    syncArgsToJson();
    return true;
}

namespace {
// 该 PID 是否仍是一个活着的 PCB_lightgraph 进程。仅 Windows 有实现；其它平台返回 true
// （保守：不认识的平台一律当“还活着”，绝不误删）。
bool pidLooksAlive(qint64 pid) {
#ifdef Q_OS_WIN
    if (pid <= 0) return false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!h) return false;                      // 打不开 ⇒ 进程已不在
    DWORD code = 0;
    const bool ok = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    CloseHandle(h);
    return ok;
#else
    Q_UNUSED(pid);
    return true;
#endif
}
}  // namespace

// 回收 temp/<PID> 中“owner 已死”的目录。只处理纯数字命名的直接子目录，
// 其它名字（以及当前进程自己的目录）一律跳过。
void MainWindow::purgeStaleTempDirs(const QString& tempRoot) {
    QDir root(tempRoot);
    if (!root.exists()) return;
    const qint64 self = QCoreApplication::applicationPid();
    const QStringList subs = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    int removed = 0;
    for (const QString& name : subs) {
        bool isPid = false;
        const qint64 pid = name.toLongLong(&isPid);
        if (!isPid || pid == self) continue;
        if (pidLooksAlive(pid)) continue;       // 另一个实例还在用，别动
        if (QDir(root.filePath(name)).removeRecursively()) ++removed;
    }
    if (removed > 0) qInfo("purged %d stale temp dir(s) under %s", removed, qPrintable(tempRoot));
}

void MainWindow::initTempWorkspace() {
    // 改动：临时工作目录从固定的 temp/ 改为按进程隔离的 temp/<PID>/。
    // 原因：原实现所有实例共用同一个 temp 目录与固定的 source.*/args.json 文件名，
    //       多实例同时运行时会发生互相删图、互相覆盖参数、自动重载串图等问题；
    // 目的：每个实例使用独立的临时目录，互不干扰，彻底隔离导入/编辑/保存的副作用。
    if (m_tempDirPath.isEmpty()) {
        const QDir appDir(QCoreApplication::applicationDirPath());
        m_tempDirPath = appDir.filePath(QString("temp/%1").arg(QCoreApplication::applicationPid()));
        // 正常退出由 ~MainWindow 删掉本进程目录；但崩溃/被强杀/断电时走不到析构，
        // 这些 <PID> 目录会一直堆着（实测本机累积 400+ 个、300+ MiB）。
        // 这里只回收「owner 进程已不存在」的目录：仍有实例在跑的目录一律不碰。
        purgeStaleTempDirs(appDir.filePath(QStringLiteral("temp")));
    }
    QDir tempDir(m_tempDirPath);
    if (!tempDir.exists()) {
        tempDir.mkpath(".");
    }
    m_tempArgsPath = tempDir.filePath("args.json");
}

void MainWindow::cleanupTempImages(const QString& keepImagePath) {
    initTempWorkspace();

    QSet<QString> keepSet;
    auto addKeep = [&keepSet](const QString& p) {
        if (!p.isEmpty()) keepSet.insert(QFileInfo(p).absoluteFilePath().toLower());
    };
    addKeep(keepImagePath);
    if (!keepImagePath.isEmpty()) {
        // 仅在替换单面图片时保留另一面临时源图；析构时 keepImagePath 为空，全部清理
        addKeep(m_sides[0].tempImagePath);
        addKeep(m_sides[1].tempImagePath);
    }

    QDir dir(m_tempDirPath);
    const QFileInfoList files = dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo& fi : files) {
        const QString ext = fi.suffix().toLower();
        if (!isSupportedImageExtension(ext)) continue;

        const QString currentAbs = fi.absoluteFilePath();
        if (keepSet.contains(currentAbs.toLower())) {
            continue;
        }
        removeFileForcing(currentAbs);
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
    root["artMode"] = isDoubleSidedMode() ? QStringLiteral("double_sided") : QStringLiteral("backlit");
    root["silkMode"] = isColorSilkMode() ? QStringLiteral("color") : QStringLiteral("normal");

    // 始终把正面参数写入顶层 controls（保持与旧版 100% 兼容）；若当前正在编辑背面，则从 m_sides[0] 读正面，从 UI 读背面
    const bool editingBack = isDoubleSidedMode() && (m_previewSide == BoardSide::Back);
    const SideControlState frontState = editingBack ? m_sides[0].controls : readSideControlsFromUI();
    QJsonObject controls = sideControlsToJson(frontState);
    controls["surfaceFinishIndex"] = combo_surfaceFinish ? combo_surfaceFinish->currentIndex() : 0;
    // 彩色丝印模式下界面工艺索引被锁为 0，但用户此前的普通丝印工艺（如喷锡）必须随工程保存，
    // 否则重载后切回普通丝印会错误恢复成 ENIG。
    controls["normalSurfaceFinishIndex"] = m_savedNormalFinishIndex;
    controls["maskColorIndex"] = combo_maskColor ? combo_maskColor->currentIndex() : 0;
    controls["lightEnable"] = check_lightEnable ? check_lightEnable->isChecked() : false;
    controls["showLEDOverlay"] = check_showLEDOverlay ? check_showLEDOverlay->isChecked() : false;
    controls["autoSense"] = s_autoSense ? s_autoSense->value() : 0;
    controls["ledRadius"] = s_ledRad ? s_ledRad->value() : 0;
    controls["ledIntensity"] = s_ledIntensity ? s_ledIntensity->value() : 0;
    root["controls"] = controls;

    QJsonObject experimental;
    experimental["edgePrefilterEnabled"] = m_edgePrefilterEnabled;
    experimental["edgePrefilterKernelSize"] = m_edgePrefilterKernelSize;
    experimental["edgePrefilterSigma"] = m_edgePrefilterSigma;
    experimental["dpEnabled"] = m_dpEnabled;
    experimental["dpTolerance"] = m_dpTolerance;
    experimental["dpLineWidth"] = m_dpLineWidth;
    experimental["edgeWidth"] = frontState.edgeWidth;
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
        o["isPoint"] = s.isPoint;
        o["catalogColorId"] = s.catalogColorId;
        o["filamentLengthMm"] = s.filamentLengthMm;
        o["smdPackage"] = s.smdPackage;
        strips.append(o);
    }
    root["ledStrips"] = strips;
    root["backlightAssembly"] = currentBacklightAssembly().toJson();

    const QString frontPath = editingBack ? m_sides[0].tempImagePath : m_tempImagePath;
    if (!frontPath.isEmpty()) {
        root["imageFileName"] = QFileInfo(frontPath).fileName();
    }

    const Regions::Model& frontRegions = editingBack ? m_sides[0].regions : m_regions;
    if (!frontRegions.items.isEmpty()) root["regions"] = frontRegions.toJson();

    if (isDoubleSidedMode()) {
        const SideControlState backState = editingBack ? readSideControlsFromUI() : m_sides[1].controls;
        const Regions::Model& backRegions = editingBack ? m_regions : m_sides[1].regions;
        const QString backPath = editingBack ? m_tempImagePath : m_sides[1].tempImagePath;
        if (!backPath.isEmpty()) {
            root["backImageFileName"] = QFileInfo(backPath).fileName();
        }
        QJsonObject backObj;
        backObj["controls"] = sideControlsToJson(backState);
        if (!backRegions.items.isEmpty()) backObj["regions"] = backRegions.toJson();
        root["backSide"] = backObj;
    }

    root["boardShape"] = currentBoardShape().toJson();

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

    const QString artStr = root.value("artMode").toString(QStringLiteral("backlit"));
    const QString silkStr = root.value("silkMode").toString(QStringLiteral("normal"));
    m_artMode = (artStr == QStringLiteral("double_sided") && !m_sides[1].origin.isNull())
        ? ArtMode::DoubleSided : ArtMode::Backlit;
    m_silkMode = (silkStr == QStringLiteral("color")) ? SilkMode::Color : SilkMode::Normal;
    m_previewSide = BoardSide::Front;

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
    auto setCombo = [](QComboBox* c, int index) {
        if (!c) return;
        int i = index;
        if (i < 0 || i >= c->count()) i = 0;
        QSignalBlocker blocker(c);
        c->setCurrentIndex(i);
    };

    m_isApplyingArgs = true;

    const int finishIdx = controls.value("surfaceFinishIndex").toInt(combo_surfaceFinish ? combo_surfaceFinish->currentIndex() : 0);
    const int normalFinishIdx = controls.value("normalSurfaceFinishIndex").toInt(finishIdx);
    m_savedNormalFinishIndex = (normalFinishIdx >= 0 && normalFinishIdx < 3) ? normalFinishIdx : finishIdx;
    setCombo(combo_surfaceFinish, m_silkMode == SilkMode::Color ? 0 : finishIdx);
    setCombo(combo_maskColor, controls.value("maskColorIndex").toInt(combo_maskColor ? combo_maskColor->currentIndex() : 0));

    SideControlState frontFallback;
    frontFallback.edgeWidth = experimental.value("edgeWidth").toInt(1);
    SideControlState frontState = sideControlsFromJson(controls, frontFallback);
    if (!controls.contains("edgeWidth") && experimental.contains("edgeWidth")) {
        frontState.edgeWidth = experimental.value("edgeWidth").toInt(frontState.edgeWidth);
    }
    applySideControlsToUI(frontState);

    setCheck(check_lightEnable, controls.value("lightEnable").toBool(check_lightEnable ? check_lightEnable->isChecked() : false));
    setCheck(check_showLEDOverlay, controls.value("showLEDOverlay").toBool(check_showLEDOverlay ? check_showLEDOverlay->isChecked() : false));
    setSlider(s_autoSense, controls.value("autoSense").toInt(s_autoSense ? s_autoSense->value() : 0));
    setSlider(s_ledRad, controls.value("ledRadius").toInt(s_ledRad ? s_ledRad->value() : 0));
    setSlider(s_ledIntensity, controls.value("ledIntensity").toInt(s_ledIntensity ? s_ledIntensity->value() : 0));

    applyBoardShapeToUI(root.contains("boardShape")
        ? BoardShapeConfig::fromJson(root.value("boardShape").toObject())
        : BoardShapeConfig());

    m_edgePrefilterEnabled = experimental.value("edgePrefilterEnabled").toBool(m_edgePrefilterEnabled);
    m_edgePrefilterKernelSize = experimental.value("edgePrefilterKernelSize").toInt(m_edgePrefilterKernelSize);
    m_edgePrefilterSigma = experimental.value("edgePrefilterSigma").toDouble(m_edgePrefilterSigma);
    m_dpEnabled = experimental.value("dpEnabled").toBool(m_dpEnabled);
    m_dpTolerance = experimental.value("dpTolerance").toDouble(m_dpTolerance);
    m_dpLineWidth = experimental.value("dpLineWidth").toInt(m_dpLineWidth);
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
        s.isPoint = o.value("isPoint").toBool(false);
        s.catalogColorId = o.value("catalogColorId").toInt(-1);
        s.filamentLengthMm = o.value("filamentLengthMm").toInt(0);
        s.smdPackage = o.value("smdPackage").toInt(1);
        m_ledStrips.append(s);
    }
    applyBacklightAssemblyToUI(root.contains("backlightAssembly")
        ? BacklightAssemblyConfig::fromJson(root.value("backlightAssembly").toObject())
        : BacklightAssemblyConfig());
    // LED-F6：工程里存的每条 radius 只是历史快照；渲染用的是全局滑块值。
    // 载入后统一同步为当前滑块值，避免同一工程里 radius 字段与实际渲染半径长期不一致。
    if (s_ledRad) {
        for (LEDStrip& strip : m_ledStrips) strip.radius = s_ledRad->value();
    }

    m_regions.clear(m_origin.size()); m_regions.items = regions;
    m_knownGlobals = globalRegionParameters();

    // 同步正面文档
    m_sides[0].origin = m_origin;
    m_sides[0].tempImagePath = m_tempImagePath;
    m_sides[0].controls = frontState;
    m_sides[0].regions = m_regions;

    // 恢复背面文档（若为双面艺术画工程）
    if (m_artMode == ArtMode::DoubleSided && !m_sides[1].origin.isNull()) {
        const QJsonObject backObj = root.value("backSide").toObject();
        m_sides[1].controls = sideControlsFromJson(backObj.value("controls").toObject(), SideControlState());
        QVector<Regions::Region> backRegions;
        if (backObj.contains("regions") && Regions::Model::fromJson(backObj.value("regions"), m_sides[1].origin.size(), backRegions)) {
            m_sides[1].regions.clear(m_sides[1].origin.size());
            m_sides[1].regions.items = backRegions;
        } else {
            m_sides[1].regions.clear(m_sides[1].origin.size());
        }
        m_sides[1].rawCopper = QImage();
        m_sides[1].previewComposite = QImage();
        m_sides[1].exportLayers.clear();
    }

    m_isApplyingArgs = false;
    updateModeUIState();
    refreshRegionUI();
    renderBothSidesIfSharedChanged();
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
    saveActiveSideFromUI();
    syncArgsToJson();

    const QImage frontImg = m_sides[0].origin.isNull() ? m_origin : m_sides[0].origin;
    if (frontImg.isNull()) return fail(QStringLiteral("源图为空"));
    // 暂存目录放在本实例的工作目录下，避免依赖系统临时目录的写权限。
    const QString stagePath = QDir(m_tempDirPath).filePath(
        QStringLiteral("stage_save_") + QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (!QDir().mkpath(stagePath)) return fail(QStringLiteral("暂存目录创建失败：") + stagePath);
    auto cleanupStage = [&stagePath]() { QDir(stagePath).removeRecursively(); };
    const QString stageImagePath = QDir(stagePath).filePath("source.png");
    const QString stageArgsPath = QDir(stagePath).filePath("args.json");
    if (!frontImg.save(stageImagePath, "PNG")) { cleanupStage(); return fail(QStringLiteral("暂存源图写入失败")); }

    QJsonObject args = projectArgs();
    args["imageFileName"] = "source.png";

    if (isDoubleSidedMode() && !m_sides[1].origin.isNull()) {
        const QString stageBackPath = QDir(stagePath).filePath("source_back.png");
        if (!m_sides[1].origin.save(stageBackPath, "PNG")) {
            cleanupStage();
            return fail(QStringLiteral("暂存背面源图写入失败"));
        }
        args["backImageFileName"] = "source_back.png";
    }

    QSaveFile file(stageArgsPath);
    if (!file.open(QIODevice::WriteOnly)) { cleanupStage(); return fail(QStringLiteral("参数文件打开失败")); }
    if (file.write(QJsonDocument(args).toJson(QJsonDocument::Compact)) < 0 || !file.commit()) { cleanupStage(); return fail(QStringLiteral("参数文件写入失败")); }

    const QString zipTempPath = QDir(stagePath).filePath("project.zip");
    if (QFile::exists(zipTempPath)) QFile::remove(zipTempPath);

    // 路径全部经环境变量传入 PowerShell，不拼接进 -Command 文本：
    // 用户名/目录名里的引号（包括 Unicode 智能引号）不会再破坏命令或被当作代码执行。
    const QString command = QStringLiteral(
        "$ErrorActionPreference='Stop';"
        "$d=$env:PCBLG_STAGE;"
        "$items=@((Join-Path $d 'source.png'),(Join-Path $d 'args.json'));"
        "if(Test-Path (Join-Path $d 'source_back.png')){$items+=(Join-Path $d 'source_back.png')};"
        "Compress-Archive -LiteralPath $items -DestinationPath (Join-Path $d 'project.zip') -Force");

    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("PCBLG_STAGE"), stagePath);
    proc.setProcessEnvironment(env);
    proc.start("powershell", QStringList() << "-NoProfile" << "-Command" << command);
    if (!proc.waitForFinished(120000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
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

    // 解压前先校验条目数量、总解压体积、压缩比与路径，防止 ZIP 炸弹写满磁盘或目录穿越。
    const QString command = QStringLiteral(
        "$ErrorActionPreference='Stop';"
        "Add-Type -AssemblyName System.IO.Compression.FileSystem;"
        "$z=[System.IO.Compression.ZipFile]::OpenRead($env:PCBLG_ZIP);"
        "try{"
        "if($z.Entries.Count -gt 64){throw 'too many entries'};"
        "[long]$total=0;"
        "foreach($e in $z.Entries){"
        "$name=$e.FullName;"
        "if($name.StartsWith('/') -or $name.StartsWith('\\') -or $name.Contains(':') -or $name.Contains('..')){throw 'unsafe entry path'};"
        "if($e.Length -lt 0){throw 'invalid entry'};"
        "$total+=$e.Length;"
        "if($total -gt 536870912){throw 'archive expands beyond 512 MiB'};"
        "if($e.Length -gt 8388608 -and ($e.CompressedLength -le 0 -or ($e.Length/$e.CompressedLength) -gt 200)){throw 'suspicious compression ratio'}"
        "};"
        "[System.IO.Compression.ZipFileExtensions]::ExtractToDirectory($z,$env:PCBLG_EXTRACT)"
        "}finally{$z.Dispose()}");

    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("PCBLG_ZIP"), zipPath);
    env.insert(QStringLiteral("PCBLG_EXTRACT"), extractRoot);
    proc.setProcessEnvironment(env);
    proc.start("powershell", QStringList() << "-NoProfile" << "-Command" << command);
    if (!proc.waitForFinished(120000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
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
    // 用 QFileInfo 取大小：未 open 的 QFile::size() 不保证 stat，上限会变成死代码。
    if (QFileInfo(extractedArgsPath).size() > 16 * 1024 * 1024) return false;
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
            if (!m_automationSuppressDialogs)
                QMessageBox::warning(this, QStringLiteral("导入失败"), QStringLiteral("含区域的工程超过像素上限，不能自动缩放。"));
            return false;
        }
        reader.setScaledSize(scaleDownToPixelLimit(rawSize, getMaxImportPixels()));
    }
    QImage loaded = reader.read().convertToFormat(QImage::Format_RGB32);
    QVector<Regions::Region> regions;
    if (loaded.isNull() || !validateProjectArgs(root, loaded.size(), regions)) return false;

    // 若为双面艺术画工程，尝试解包背面源图
    QImage loadedBack;
    const bool projectWantsDoubleSided = root.value("artMode").toString() == QStringLiteral("double_sided");
    if (projectWantsDoubleSided) {
        if (!root.contains("backImageFileName") || root["backImageFileName"].toString().isEmpty()) {
            if (!m_automationSuppressDialogs)
                QMessageBox::warning(this, QStringLiteral("导入失败"), QStringLiteral("双面工程缺少背面图信息，已取消导入以保护原工程数据。"));
            return false;
        }
        const QString backName = root["backImageFileName"].toString();
        if (!backName.isEmpty() && !backName.contains('/') && !backName.contains('\\')) {
            QString extractedBackPath;
            for (const QString& path : extractedImages) {
                if (QFileInfo(path).fileName().compare(backName, Qt::CaseInsensitive) == 0) {
                    extractedBackPath = path;
                    break;
                }
            }
            if (!extractedBackPath.isEmpty()) {
                QImageReader backReader(extractedBackPath);
                backReader.setAutoTransform(true);
                const QSize backRawSize = backReader.size();
                if (qint64(backRawSize.width()) * backRawSize.height() >= getMaxImportPixels()) {
                    if (root.contains("regions")) {
                        if (!m_automationSuppressDialogs)
                            QMessageBox::warning(this, QStringLiteral("导入失败"), QStringLiteral("含区域的工程背面图超过像素上限，不能自动缩放。"));
                        return false;
                    }
                    backReader.setScaledSize(scaleDownToPixelLimit(backRawSize, getMaxImportPixels()));
                }
                QImage backImg = backReader.read();
                if (!backImg.isNull()) {
                    backImg = backImg.convertToFormat(QImage::Format_RGB32);
                    if (backImg.size() != loaded.size()) {
                        backImg = backImg.scaled(loaded.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                         .convertToFormat(QImage::Format_RGB32);
                    }
                    loadedBack = backImg;
                }
            }
        }
        if (loadedBack.isNull()) {
            if (!m_automationSuppressDialogs)
                QMessageBox::warning(this, QStringLiteral("导入失败"), QStringLiteral("双面工程缺少可解码的背面图，已取消导入以保护原工程数据。"));
            return false;
        }
    }

    // 解码和校验完成后才准备替换，失败不删除当前临时源图。
    const QString target = QDir(m_tempDirPath).filePath("source_" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".png");
    if (!loaded.save(target, "PNG")) return false;

    QString targetBack;
    if (!loadedBack.isNull()) {
        targetBack = QDir(m_tempDirPath).filePath("source_back_" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".png");
        if (!loadedBack.save(targetBack, "PNG")) {
            QFile::remove(target);
            return false;
        }
    }

    QJsonObject applied = root;
    applied["imageFileName"] = QFileInfo(target).fileName();
    if (!targetBack.isEmpty()) applied["backImageFileName"] = QFileInfo(targetBack).fileName();
    QSaveFile file(m_tempArgsPath);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(applied).toJson()) < 0 || !file.commit()) {
        QFile::remove(target);
        if (!targetBack.isEmpty()) QFile::remove(targetBack);
        return false;
    }

    m_sides[0] = SideDocument();
    m_sides[1] = SideDocument();
    m_boardDxfPath.clear();
    m_origin = loaded; m_cachedRenderOrigin = QImage(); m_cachedRenderOriginSourceKey = 0;
    updatePreviewEmptyState();
    m_tempImagePath = target; m_previewZoom = 1; m_previewPan = QPointF(); m_isPlacing = false; m_isPanningPreview = false;
    m_sides[0].origin = loaded;
    m_sides[0].tempImagePath = target;
    m_sides[0].tempImageMTimeMs = fileStampMs(QFileInfo(target));
    m_sides[0].tempImageSize = QFileInfo(target).size();
    if (!loadedBack.isNull()) {
        m_sides[1].origin = loadedBack;
        m_sides[1].tempImagePath = targetBack;
        m_sides[1].tempImageMTimeMs = fileStampMs(QFileInfo(targetBack));
        m_sides[1].tempImageSize = QFileInfo(targetBack).size();
    }
    btn_export->setEnabled(true);
    if (btn_exportEprj3) btn_exportEprj3->setEnabled(true);
    if (m_btnEditCrop) m_btnEditCrop->setEnabled(true);
    if (m_editCropAction) m_editCropAction->setEnabled(true);
    if (action_exportLayers) action_exportLayers->setEnabled(true);
    if (action_exportEprj3) action_exportEprj3->setEnabled(true);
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

    const bool ok = (isDoubleSidedMode() && m_previewSide == BoardSide::Back)
        ? loadBackImageFromPath(m_tempImagePath, true, true)
        : loadImageFromPath(m_tempImagePath, true);
    if (!ok) {
        QMessageBox::warning(this, AppLang::tr("提示", "Notice"), AppLang::tr("检测到画图图片已变更，但重新载入失败。", "Detected Paint image change, but failed to reload."));
    }
}

bool MainWindow::exportAllLayersToDirectory(const QString& directory) {
    if (m_origin.isNull() || directory.isEmpty()) return false;

    if (m_fullResolutionGeneration != m_progressiveRenderController.currentGeneration()) {
        // 用户在渐进阶段点击导出时，先同步补齐当前参数对应的原图生产层。
        updateProcess();
    }

    const QString finishType = currentSurfaceFinishKey();
    const QString finishName = finishType.contains("沉金") ? "ENIG"
                             : finishType.contains("OSP") ? "OSP"
                             : "HASL";
    const bool colorSilk = isColorSilkMode();
    const BoardShapeConfig boardShape = currentBoardShape();

    const QSize artSize = !m_sides[0].origin.isNull() ? m_sides[0].origin.size() : m_origin.size();
    if (isDoubleSidedMode()) {
        renderInactiveSideIfNeeded();
        QMap<QString, QImage> allSix;
        for (auto it = m_sides[0].exportLayers.constBegin(); it != m_sides[0].exportLayers.constEnd(); ++it)
            allSix.insert(it.key(), it.value());
        for (auto it = m_sides[1].exportLayers.constBegin(); it != m_sides[1].exportLayers.constEnd(); ++it)
            allSix.insert(it.key(), it.value());
        return m_layerGenerator.exportLayersToFiles(allSix, directory, finishName, QVector<LEDStrip>(), false, colorSilk, &boardShape, artSize);
    }

    return m_layerGenerator.exportLayersToFiles(m_layers, directory, finishName, m_ledStrips, true, colorSilk, &boardShape, artSize);
}

Eprj3ExportResult MainWindow::exportEprj3ToDirectory(const Eprj3ExportOptions& options) {
    Eprj3ExportResult res;
    if (m_origin.isNull()) {
        res.errorMessage = AppLang::tr("请先导入图片后再导出 .eprj3 工程。", "Please load an image before exporting .eprj3.");
        return res;
    }

    if (m_fullResolutionGeneration != m_progressiveRenderController.currentGeneration()) {
        updateProcess();
    }
    if (isDoubleSidedMode()) {
        renderInactiveSideIfNeeded();
    }

    Eprj3ExportInput in;
    in.doubleSided = isDoubleSidedMode();
    in.colorSilk = isColorSilkMode();
    in.surfaceFinishKey = currentSurfaceFinishKey();
    in.maskColorKey = currentMaskColorKey();
    in.boardShape = currentBoardShape();
    in.sourceSize = !m_sides[0].origin.isNull() ? m_sides[0].origin.size() : m_origin.size();

    in.topCopper = m_sides[0].rawCopper;
    in.topMask   = m_sides[0].rawMask;
    in.topSilk   = m_sides[0].rawSilk;

    if (in.doubleSided) {
        in.bottomCopper = m_sides[1].rawCopper;
        in.bottomMask   = m_sides[1].rawMask;
        in.bottomSilk   = m_sides[1].rawSilk;
    } else {
        in.bottomMask = m_sides[0].rawBottom;
        in.ledStrips  = m_ledStrips;
    }

    return Eprj3Exporter::exportProject(in, options);
}

void MainWindow::exportEprj3Project() {
    if (m_origin.isNull()) return;

    const QSize refSize = !m_sides[0].origin.isNull() ? m_sides[0].origin.size() : m_origin.size();
    const double aspect = (refSize.height() > 0) ? (double(refSize.width()) / double(refSize.height())) : 1.0;
    const bool hasImportedPhys = (m_boardPhysicalWidthMm > 0.5 && m_boardPhysicalHeightMm > 0.5);
    double defaultW = 0.0, defaultH = 0.0;
    if (hasImportedPhys) {
        defaultW = m_boardPhysicalWidthMm;
        defaultH = m_boardPhysicalHeightMm;
    } else if (aspect > 0.0 && std::isfinite(aspect)) {
        if (aspect >= 1.0) {
            defaultW = 100.0;
            defaultH = std::round((100.0 / aspect) * 100.0) / 100.0;
        } else {
            defaultH = 100.0;
            defaultW = std::round(100.0 * aspect * 100.0) / 100.0;
        }
        // 极端长宽比：若短边四舍五入后低于对话框下限 0.1mm，则由下限短边反推长边，
        // 避免“默认值自己就违反宽高比容差”。
        if (defaultW < 0.1) {
            defaultW = 0.1;
            defaultH = std::round((0.1 / aspect) * 100.0) / 100.0;
        }
        if (defaultH < 0.1) {
            defaultH = 0.1;
            defaultW = std::round((0.1 * aspect) * 100.0) / 100.0;
        }
        defaultW = qBound(0.1, defaultW, 500.0);
        defaultH = qBound(0.1, defaultH, 500.0);
    } else {
        defaultW = 100.0;
        defaultH = 100.0;
    }

    QSettings settings;
    const QString savedDir = settings.value(QStringLiteral("eprj3/lastDir"), Eprj3Exporter::defaultProjectsDirectory()).toString();
    const QString initialDir = QDir(savedDir).exists() ? savedDir : Eprj3Exporter::defaultProjectsDirectory();

    QString defaultName = QStringLiteral("PCB_Art");
    if (!m_sides[0].tempImagePath.isEmpty()) {
        const QString base = QFileInfo(m_sides[0].tempImagePath).completeBaseName();
        if (!base.isEmpty() && !base.startsWith(QStringLiteral("source"), Qt::CaseInsensitive)) {
            defaultName = Eprj3Exporter::sanitizeProjectName(base);
        }
    }

    QDialog dlg(this);
    dlg.setWindowTitle(AppLang::tr("导出嘉立创EDA工程 (.eprj3)", "Export JLCEDA Project (.eprj3)"));
    dlg.setModal(true);
    dlg.setMinimumWidth(480);

    QVBoxLayout *lay = new QVBoxLayout(&dlg);
    lay->setSpacing(10);

    QGridLayout *form = new QGridLayout;
    form->setHorizontalSpacing(8);
    form->setVerticalSpacing(8);

    QLineEdit *editName = new QLineEdit(defaultName, &dlg);
    form->addWidget(new QLabel(AppLang::tr("工程名称:", "Project Name:"), &dlg), 0, 0);
    form->addWidget(editName, 0, 1, 1, 2);

    QLineEdit *editDir = new QLineEdit(QDir::toNativeSeparators(initialDir), &dlg);
    QPushButton *btnBrowse = new QPushButton(AppLang::tr("浏览...", "Browse..."), &dlg);
    form->addWidget(new QLabel(AppLang::tr("保存目录:", "Save Folder:"), &dlg), 1, 0);
    form->addWidget(editDir, 1, 1);
    form->addWidget(btnBrowse, 1, 2);

    QDoubleSpinBox *spinW = new QDoubleSpinBox(&dlg);
    // 2 位小数 + 下限 0.1mm：极端长宽比（如 22:1）或小尺寸下等比计算不会被舍入/夹取破坏。
    spinW->setRange(0.1, 500.0);
    spinW->setDecimals(2);
    spinW->setSuffix(QStringLiteral(" mm"));
    spinW->setValue(defaultW);

    QDoubleSpinBox *spinH = new QDoubleSpinBox(&dlg);
    spinH->setRange(0.1, 500.0);
    spinH->setDecimals(2);
    spinH->setSuffix(QStringLiteral(" mm"));
    spinH->setValue(defaultH);

    QCheckBox *chkLockAspect = new QCheckBox(AppLang::tr("锁定纵横比", "Lock Aspect Ratio"), &dlg);
    chkLockAspect->setChecked(true);

    form->addWidget(new QLabel(AppLang::tr("板宽:", "Board Width:"), &dlg), 2, 0);
    form->addWidget(spinW, 2, 1);
    form->addWidget(chkLockAspect, 2, 2);

    form->addWidget(new QLabel(AppLang::tr("板高:", "Board Height:"), &dlg), 3, 0);
    form->addWidget(spinH, 3, 1);
    lay->addLayout(form);

    QCheckBox *chkSimplify = new QCheckBox(
        AppLang::tr("轻度轮廓简化（减小文件体积，适合超大高分辨率图案）",
                    "Light contour simplification (smaller file size for very high-res artwork)"),
        &dlg);
    chkSimplify->setChecked(false);
    lay->addWidget(chkSimplify);

    QLabel *summaryLbl = new QLabel(&dlg);
    summaryLbl->setWordWrap(true);
    summaryLbl->setStyleSheet(QStringLiteral("QLabel { color: #d0d0d0; font-size: 12px; padding: 8px; background: #232323; border: 1px solid #3c3c3c; border-radius: 6px; }"));
    lay->addWidget(summaryLbl);

    // 异步通过嘉立创 EDA CLI 检测当前是否为半离线（HALF_OFFLINE）或离线（OFFLINE）模式
    auto detectedJlc = std::make_shared<JlcEdaCli::ModeInfo>();
    auto detectedDone = std::make_shared<bool>(false);
    QLabel *jlcDetectLbl = new QLabel(
        AppLang::tr("嘉立创 CLI 检测：正在检测本地嘉立创 EDA 运行模式...",
                    "JLCEDA CLI: Detecting local JLCEDA Pro run mode..."),
        &dlg);
    jlcDetectLbl->setWordWrap(true);
    jlcDetectLbl->setOpenExternalLinks(true);
    jlcDetectLbl->setStyleSheet(QStringLiteral("QLabel { color: #a8a8a8; font-size: 12px; padding: 6px 8px; background: #232323; border: 1px solid #383838; border-radius: 6px; }"));
    lay->addWidget(jlcDetectLbl);

    JlcEdaCli::detectModeAsync(&dlg, [jlcDetectLbl, detectedJlc, detectedDone](const JlcEdaCli::ModeInfo& info) {
        *detectedJlc = info;
        *detectedDone = true;
        if (info.isHalfOffline()) {
            jlcDetectLbl->setStyleSheet(QStringLiteral("QLabel { color: #a7d9b0; font-size: 12px; padding: 6px 8px; background: #242d26; border: 1px solid #354c3a; border-radius: 6px; }"));
            jlcDetectLbl->setText(AppLang::tr(
                "✓ 检测到嘉立创 EDA 专业版（半离线模式 HALF_OFFLINE）：导出后支持「一键导入进入 3D 预览」与「一键 PCB 打样直达下单页」。",
                "✓ Detected JLCEDA Pro (HALF_OFFLINE): One-Click 3D Preview and One-Click PCB Ordering will be available after export."));
        } else if (info.isOffline()) {
            jlcDetectLbl->setStyleSheet(QStringLiteral("QLabel { color: #e6cc8a; font-size: 12px; padding: 6px 8px; background: #302b20; border: 1px solid #52462d; border-radius: 6px; }"));
            jlcDetectLbl->setText(AppLang::tr(
                "✓ 检测到嘉立创 EDA 专业版（离线模式 OFFLINE）：导出后支持「一键导入进入 3D 预览」，点「一键 PCB 打样」将自动临时切半离线获取下单页。",
                "✓ Detected JLCEDA Pro (OFFLINE): One-Click 3D Preview works directly; One-Click PCB Order auto-switches to HALF_OFFLINE to get the order URL."));
        } else if (info.bridgeConnected) {
            jlcDetectLbl->setText(AppLang::tr(
                "检测到嘉立创 EDA 当前为在线模式（%1），不启用本地 CLI 一键导入；导出后可在客户端手动打开 .eprj3。",
                "Detected JLCEDA Pro in online mode (%1); local CLI one-click actions require HALF_OFFLINE or OFFLINE.").arg(info.mode));
        } else if (info.cliFound) {
            jlcDetectLbl->setText(AppLang::tr(
                "已检测到本机安装了嘉立创 EDA 专业版，但尚未启动；导出完成后可一键启动客户端并使用 3D 预览与一键打样。",
                "JLCEDA Pro is installed but not running; you can launch it with one click after export."));
        } else {
            jlcDetectLbl->setText(AppLang::tr(
                "未检测到嘉立创 EDA 专业版 CLI（<a style='color:#9ecbff;' href='%1'>点此前往官网下载安装</a>，安装并设为半离线/离线模式后即可一键 3D 预览与一键打样）。",
                "JLCEDA Pro CLI not detected (<a style='color:#9ecbff;' href='%1'>Download from official site</a>; set Half-Offline/Offline mode for one-click 3D & PCB ordering).")
                .arg(JlcEdaCli::officialDownloadUrl()));
        }
    });

    const BoardShapeConfig shape = currentBoardShape();
    auto refreshSummary = [&]() {
        const QString projName = Eprj3Exporter::sanitizeProjectName(editName->text());
        const double wMm = spinW->value();
        const double hMm = spinH->value();
        const double shortMm = qMin(wMm, hMm);
        const double rMm = (shape.cornerRadiusPct / 100.0) * shortMm;
        const double holeMm = shape.holeEnabled ? (shape.holeDiameterPct / 100.0) * shortMm : 0.0;
        const QString artDesc = isDoubleSidedMode()
            ? AppLang::tr("双面艺术画（6 层）", "Double-Sided (6 layers)")
            : AppLang::tr("透光艺术画（4 层 + 灯条文档线）", "Backlit (4 layers + LED doc lines)");
        const QString silkDesc = isColorSilkMode()
            ? AppLang::tr("彩色丝印（OBJ+BLOB，3D 设为 colorfulSilk + 白油沉金）", "Color Silkscreen (OBJ+BLOB, colorfulSilk + White/ENIG)")
            : AppLang::tr("普通丝印（矢量轮廓）", "Normal Silkscreen (vector contours)");
        const QString outlineDesc = shape.hasCustomOutline()
            ? AppLang::tr("自定义 DXF 轮廓（%1 顶点）", "Custom DXF Outline (%1 pts)").arg(shape.customOutlineNorm.size())
            : (shape.cornerRadiusPct > 0
                ? AppLang::tr("圆角 R=%1 mm", "Corner R=%1 mm").arg(rMm, 0, 'f', 1)
                : AppLang::tr("直角板框", "Sharp corners"));
        const QString holeGeomDesc = shape.holeShape == BoardShapeConfig::Slot
            ? AppLang::tr("长条圆角开槽 %1×%2 mm", "Slot %1×%2 mm")
                .arg((shape.holeSlotLengthPct / 100.0) * shortMm, 0, 'f', 1)
                .arg(holeMm, 0, 'f', 1)
            : AppLang::tr("圆孔 Ø%1 mm", "Hole Ø%1 mm").arg(holeMm, 0, 'f', 1);
        const QString holeFullDesc = shape.holeExternalTab
            ? AppLang::tr("%1（外置挂耳 · %2）", "%1 (External Tab · %2)")
                .arg(holeGeomDesc, shape.holeMetalRing ? QStringLiteral("PTH 金属环") : QStringLiteral("NPTH 光槽/孔"))
            : QStringLiteral("%1（%2）").arg(holeGeomDesc, shape.holeMetalRing ? QStringLiteral("PTH 金属环") : QStringLiteral("NPTH 光槽/孔"));
        const QString shapeDesc = shape.holeEnabled
            ? AppLang::tr("%1，%2", "%1, %2").arg(outlineDesc, holeFullDesc)
            : AppLang::tr("%1，无开孔", "%1, No hole").arg(outlineDesc);
        const QString outFile = QDir::toNativeSeparators(
            QDir(QDir(editDir->text().trimmed()).filePath(projName)).filePath(projName + QStringLiteral(".eprj3")));
        summaryLbl->setText(AppLang::tr(
            "导出内容：%1 · %2\n板框外形：%3\n输出路径：%4",
            "Contents: %1 · %2\nBoard Shape: %3\nOutput: %4")
            .arg(artDesc, silkDesc, shapeDesc, outFile));
    };

    connect(btnBrowse, &QPushButton::clicked, &dlg, [&]() {
        const QString d = QFileDialog::getExistingDirectory(&dlg, AppLang::tr("选择工程保存目录", "Select Project Parent Directory"), editDir->text());
        if (!d.isEmpty()) {
            editDir->setText(QDir::toNativeSeparators(d));
            refreshSummary();
        }
    });
    connect(spinW, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &dlg, [&](double v) {
        if (chkLockAspect->isChecked() && aspect > 0.0) {
            QSignalBlocker b(spinH);
            spinH->setValue(qBound(spinH->minimum(), v / aspect, spinH->maximum()));
        }
        refreshSummary();
    });
    connect(spinH, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &dlg, [&](double v) {
        if (chkLockAspect->isChecked() && aspect > 0.0) {
            QSignalBlocker b(spinW);
            spinW->setValue(qBound(spinW->minimum(), v * aspect, spinW->maximum()));
        }
        refreshSummary();
    });
    connect(editName, &QLineEdit::textChanged, &dlg, [&](const QString&) { refreshSummary(); });
    connect(editDir, &QLineEdit::textChanged, &dlg, [&](const QString&) { refreshSummary(); });
    refreshSummary();

    QDialogButtonBox *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    box->button(QDialogButtonBox::Ok)->setText(AppLang::tr("导出工程", "Export Project"));
    box->button(QDialogButtonBox::Cancel)->setText(AppLang::tr("取消", "Cancel"));
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(box);

    if (dlg.exec() != QDialog::Accepted) return;

    Eprj3ExportOptions opts;
    opts.parentDirectory = editDir->text().trimmed();
    opts.projectName = editName->text().trimmed();
    opts.widthMm = spinW->value();
    opts.heightMm = spinH->value();
    opts.simplifyContours = chkSimplify->isChecked();

    if (opts.parentDirectory.isEmpty()) return;
    settings.setValue(QStringLiteral("eprj3/lastDir"), opts.parentDirectory);

    QApplication::setOverrideCursor(Qt::WaitCursor);
    const Eprj3ExportResult res = exportEprj3ToDirectory(opts);
    QApplication::restoreOverrideCursor();

    if (res.ok) {
        showEprj3ExportResultDialog(
            res,
            *detectedDone,
            detectedJlc->exePath,
            detectedJlc->bridgeConnected ? detectedJlc->mode : QString());
    } else {
        QMessageBox::warning(this, AppLang::tr("导出失败", "Export Failed"),
                             res.errorMessage.isEmpty()
                                 ? AppLang::tr("导出 .eprj3 工程时发生未知错误。", "Unknown error while exporting .eprj3 project.")
                                 : res.errorMessage);
    }
}

void MainWindow::showEprj3ExportResultDialog(const Eprj3ExportResult& res,
                                             bool hasPreDetectedJlc,
                                             const QString& preDetectedExe,
                                             const QString& preDetectedMode)
{
    // 使用非模态持久窗口，点击“一键导入并进入 3D 预览”或“一键 PCB 打样”时绝不关闭本弹窗，也绝不隐藏本软件主窗口
    auto *dlg = new QDialog(this, Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
    dlg->setObjectName(QStringLiteral("eprj3ResultDialog"));
    dlg->setAttribute(Qt::WA_DeleteOnClose, true);
    dlg->setModal(false);
    dlg->setWindowTitle(AppLang::tr("导出 .eprj3 成功", ".eprj3 Export Succeeded"));
    dlg->setMinimumWidth(520);

    auto *root = new QVBoxLayout(dlg);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(10);

    auto *headline = new QLabel(
        AppLang::tr("<b>嘉立创 EDA 专业版工程（.eprj3）已成功导出！</b>",
                    "<b>JLCEDA Pro Project (.eprj3) Exported Successfully!</b>"),
        dlg);
    headline->setStyleSheet(QStringLiteral("QLabel { font-size: 14px; color: #f2f2f2; }"));
    root->addWidget(headline);

    auto *infoBox = new QLabel(
        AppLang::tr(
            "工程文件：%1\n"
            "矢量图层：%2 个（共 %3 条轮廓环） · 彩色丝印贴图：%4 张",
            "Project File: %1\n"
            "Vector Layers: %2 (%3 contour loops) · Color Silkscreen Images: %4")
            .arg(QDir::toNativeSeparators(res.eprj3FilePath))
            .arg(res.vectorLayerCount)
            .arg(res.totalSubpaths)
            .arg(res.colorImageCount),
        dlg);
    infoBox->setWordWrap(true);
    infoBox->setTextInteractionFlags(Qt::TextSelectableByMouse);
    infoBox->setStyleSheet(QStringLiteral(
        "QLabel { color: #d4d4d4; font-size: 12px; padding: 8px 10px; background: #232323; border: 1px solid #3a3a3a; border-radius: 6px; }"));
    root->addWidget(infoBox);

    // 嘉立创 CLI 模式检测与快捷联动区（仅当检测到 HALF_OFFLINE 或 OFFLINE 时显示两大一键按钮）
    auto *jlcGroup = new QGroupBox(AppLang::tr("嘉立创 EDA 快捷联动（CLI）", "JLCEDA Pro Quick Actions (CLI)"), dlg);
    auto *jlcLay = new QVBoxLayout(jlcGroup);
    jlcLay->setSpacing(8);

    auto *jlcStatusLbl = new QLabel(dlg);
    jlcStatusLbl->setWordWrap(true);
    jlcStatusLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
    jlcStatusLbl->setOpenExternalLinks(true);
    jlcStatusLbl->setStyleSheet(QStringLiteral("QLabel { color: #bdbdbd; font-size: 12px; }"));
    jlcLay->addWidget(jlcStatusLbl);

    auto *jlcBtnRow = new QHBoxLayout;
    jlcBtnRow->setSpacing(8);

    const bool isColorSilk = isColorSilkMode();

    auto *btnOpen3D = new QPushButton(AppLang::tr("一键导入并进入 3D 预览", "One-Click Import & 3D Preview"), jlcGroup);
    btnOpen3D->setObjectName(QStringLiteral("btnJlcOpen3D"));
    btnOpen3D->setMinimumHeight(32);
    btnOpen3D->setVisible(false);

    auto *btnOrderPcb = new QPushButton(
        isColorSilk
            ? AppLang::tr("打开嘉立创 EDA（PCB 界面打样）", "Open in JLCEDA Pro (PCB View)")
            : AppLang::tr("嘉立创一键 PCB 打样（直达下单页）", "One-Click JLCPCB Order (Open Web)"),
        jlcGroup);
    btnOrderPcb->setObjectName(QStringLiteral("btnJlcOrderPcb"));
    btnOrderPcb->setProperty("accent", true);
    btnOrderPcb->setMinimumHeight(32);
    btnOrderPcb->setVisible(false);

    auto *btnLaunchJlc = new QPushButton(AppLang::tr("一键启动嘉立创 EDA 专业版", "Launch JLCEDA Pro Client"), jlcGroup);
    btnLaunchJlc->setObjectName(QStringLiteral("btnJlcLaunch"));
    btnLaunchJlc->setProperty("accent", true);
    btnLaunchJlc->setMinimumHeight(32);
    btnLaunchJlc->setVisible(false);

    auto *btnDownloadJlc = new QPushButton(AppLang::tr("一键前往官网下载安装嘉立创 EDA 专业版", "Download JLCEDA Pro (Official Site)"), jlcGroup);
    btnDownloadJlc->setObjectName(QStringLiteral("btnJlcDownload"));
    btnDownloadJlc->setProperty("accent", true);
    btnDownloadJlc->setMinimumHeight(32);
    btnDownloadJlc->setVisible(false);

    jlcBtnRow->addWidget(btnOpen3D);
    jlcBtnRow->addWidget(btnOrderPcb);
    jlcBtnRow->addWidget(btnLaunchJlc);
    jlcBtnRow->addWidget(btnDownloadJlc);
    jlcLay->addLayout(jlcBtnRow);

    auto *jlcProgressBar = new QProgressBar(jlcGroup);
    jlcProgressBar->setObjectName(QStringLiteral("jlcProgressBar"));
    jlcProgressBar->setRange(0, 100);
    jlcProgressBar->setValue(0);
    jlcProgressBar->setTextVisible(true);
    jlcProgressBar->setFormat(QStringLiteral("%p%"));
    jlcProgressBar->setFixedHeight(18);
    jlcProgressBar->hide();
    jlcLay->addWidget(jlcProgressBar);

    auto *jlcOpStatus = new QLabel(dlg);
    jlcOpStatus->setWordWrap(true);
    jlcOpStatus->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::MinimumExpanding);
    jlcOpStatus->setOpenExternalLinks(true);
    jlcOpStatus->setTextInteractionFlags(Qt::TextBrowserInteraction);
    jlcOpStatus->setStyleSheet(QStringLiteral(
        "QLabel { color: #c8c8c8; font-size: 12px; padding: 6px 8px; background: #232323; border: 1px solid #3a3a3a; border-radius: 5px; }"));
    jlcOpStatus->hide();
    jlcLay->addWidget(jlcOpStatus);

    root->addWidget(jlcGroup);

    auto curInfo = std::make_shared<JlcEdaCli::ModeInfo>();
    auto applyModeInfo = [dlg, jlcStatusLbl, btnOpen3D, btnOrderPcb, btnLaunchJlc, btnDownloadJlc, curInfo, isColorSilk](const JlcEdaCli::ModeInfo& info) {
        *curInfo = info;
        dlg->setProperty("jlcMode", info.mode);
        dlg->setProperty("jlcCliFound", info.cliFound);
        if (info.isHalfOfflineOrOffline()) {
            btnOpen3D->setVisible(true);
            btnOrderPcb->setVisible(true);
            btnLaunchJlc->setVisible(false);
            btnDownloadJlc->setVisible(false);
            if (info.isHalfOffline()) {
                jlcStatusLbl->setStyleSheet(QStringLiteral("QLabel { color: #a7d9b0; font-size: 12px; }"));
                jlcStatusLbl->setText(AppLang::tr(
                    "✓ 已检测到嘉立创 EDA 专业版（半离线模式 HALF_OFFLINE）。点击下方按钮后本软件窗口将保持开启不消失：",
                    "✓ JLCEDA Pro detected (HALF_OFFLINE). PCB_lightgraph stays open when launching:"));
            } else {
                jlcStatusLbl->setStyleSheet(QStringLiteral("QLabel { color: #e6cc8a; font-size: 12px; }"));
                jlcStatusLbl->setText(isColorSilk
                    ? AppLang::tr(
                        "✓ 已检测到嘉立创 EDA 专业版（离线模式 OFFLINE）。可直接打开 3D 预览或进入 PCB 界面手动「导出 → PCB/FPC 一键打样」：",
                        "✓ JLCEDA Pro detected (OFFLINE). Open 3D Preview or PCB View directly to order via Export → PCB/FPC Order:")
                    : AppLang::tr(
                        "✓ 已检测到嘉立创 EDA 专业版（离线模式 OFFLINE）。支持一键导入进入 3D 预览；点「一键 PCB 打样」会自动临时切半离线获取下单页并恢复：",
                        "✓ JLCEDA Pro detected (OFFLINE). 3D Preview works directly; One-Click PCB Order auto-switches to HALF_OFFLINE and restores afterwards:"));
            }
        } else {
            btnOpen3D->setVisible(false);
            btnOrderPcb->setVisible(false);
            btnLaunchJlc->setVisible(info.cliFound && !info.bridgeConnected);
            btnDownloadJlc->setVisible(!info.cliFound);
            jlcStatusLbl->setStyleSheet(QStringLiteral("QLabel { color: #a8a8a8; font-size: 12px; }"));
            if (info.bridgeConnected) {
                jlcStatusLbl->setText(AppLang::tr(
                    "当前嘉立创 EDA 为在线模式（%1），未启用本地 CLI 一键导入；请直接在客户端通过「文件 → 打开 → 工程」选择 .eprj3。",
                    "JLCEDA Pro is in %1 mode (CLI buttons require HALF_OFFLINE or OFFLINE). Open the .eprj3 manually in JLCEDA Pro.").arg(info.mode));
            } else if (info.cliFound) {
                jlcStatusLbl->setText(AppLang::tr(
                    "已检测到本机安装了嘉立创 EDA 专业版，但客户端尚未运行。点击下方按钮一键启动后将自动重连并解锁 3D 预览与一键打样：",
                    "JLCEDA Pro is installed but not currently running. Click below to launch it and auto-connect:"));
            } else {
                jlcStatusLbl->setText(AppLang::tr(
                    "未探测到嘉立创 EDA 专业版客户端（CLI 需要桌面客户端 v4.1.70 及以上并设为半离线/离线模式）。可点击下方按钮直接前往官网下载安装：",
                    "JLCEDA Pro desktop client CLI not detected (requires v4.1.70+ in Half-Offline or Offline mode). Download from the official website:"));
            }
        }
        dlg->adjustSize();
    };

    if (hasPreDetectedJlc) {
        JlcEdaCli::ModeInfo pre;
        pre.cliFound = !preDetectedExe.isEmpty();
        pre.bridgeConnected = !preDetectedMode.isEmpty();
        pre.exePath = preDetectedExe;
        pre.mode = preDetectedMode.toUpper();
        applyModeInfo(pre);
    } else {
        jlcStatusLbl->setText(AppLang::tr("正在通过嘉立创 CLI 检测运行模式...", "Detecting JLCEDA Pro CLI mode..."));
        JlcEdaCli::detectModeAsync(dlg, applyModeInfo);
    }

    const QString eprj3Path = res.eprj3FilePath;
    const QString projectDir = res.projectDir;
    const QString maskColorKey = currentMaskColorKey();
    const QString finishKey = currentSurfaceFinishKey();
    const QString maskDisplay = combo_maskColor ? combo_maskColor->currentText() : maskColorKey;
    const QString finishDisplay = combo_surfaceFinish ? combo_surfaceFinish->currentText() : finishKey;
    auto activeVisibleSessionId = std::make_shared<QString>();

    // 弹窗关闭时优雅释放 CLI 会话（不销毁嘉立创可见窗口，用户可继续在嘉立创内自由操作）
    QObject::connect(dlg, &QDialog::finished, dlg, [curInfo, activeVisibleSessionId](int) {
        if (!activeVisibleSessionId->isEmpty() && !curInfo->exePath.isEmpty()) {
            JlcEdaCli::releaseSessionAsync(curInfo->exePath, *activeVisibleSessionId, false);
            activeVisibleSessionId->clear();
        }
    });

    QObject::connect(btnDownloadJlc, &QPushButton::clicked, dlg, [jlcOpStatus, dlg]() {
        const QString url = JlcEdaCli::officialDownloadUrl();
        if (qEnvironmentVariableIntValue("PCBLG_SUPPRESS_BROWSER_OPEN") != 1) {
            QDesktopServices::openUrl(QUrl(url));
        }
        jlcOpStatus->setStyleSheet(QStringLiteral(
            "QLabel { color: #a7d9b0; font-size: 12px; padding: 6px 8px; background: #242d26; border: 1px solid #354c3a; border-radius: 5px; }"));
        jlcOpStatus->setText(AppLang::tr(
            "已打开嘉立创 EDA 专业版官方下载页：<br><a style='color:#9ecbff;' href='%1'>%1</a><br>安装并开启半离线/离线模式后，点击下方「重新检测嘉立创 CLI」即可一键 3D 预览与打样。",
            "Opened official JLCEDA Pro download page:<br><a style='color:#9ecbff;' href='%1'>%1</a><br>After installing & enabling Half-Offline/Offline mode, click Re-detect CLI.")
            .arg(url.toHtmlEscaped()));
        jlcOpStatus->show();
        dlg->adjustSize();
    });

    QObject::connect(btnLaunchJlc, &QPushButton::clicked, dlg, [dlg, btnLaunchJlc, jlcOpStatus, curInfo, applyModeInfo]() {
        if (curInfo->exePath.isEmpty()) return;
        btnLaunchJlc->setEnabled(false);
        QProcess::startDetached(curInfo->exePath, {});
        jlcOpStatus->setStyleSheet(QStringLiteral(
            "QLabel { color: #d0d0d0; font-size: 12px; padding: 6px 8px; background: #232323; border: 1px solid #3a3a3a; border-radius: 5px; }"));
        jlcOpStatus->setText(AppLang::tr("正在启动嘉立创 EDA 专业版并等待 CLI 就绪...",
                                         "Launching JLCEDA Pro and waiting for CLI bridge..."));
        jlcOpStatus->show();
        dlg->adjustSize();

        auto tries = std::make_shared<int>(0);
        auto *pollTimer = new QTimer(dlg);
        pollTimer->setInterval(1500);
        QObject::connect(pollTimer, &QTimer::timeout, dlg, [dlg, pollTimer, tries, btnLaunchJlc, jlcOpStatus, applyModeInfo]() {
            (*tries)++;
            JlcEdaCli::detectModeAsync(dlg, [dlg, pollTimer, tries, btnLaunchJlc, jlcOpStatus, applyModeInfo](const JlcEdaCli::ModeInfo& info) {
                if (info.bridgeConnected) {
                    pollTimer->stop();
                    pollTimer->deleteLater();
                    btnLaunchJlc->setEnabled(true);
                    jlcOpStatus->hide();
                    applyModeInfo(info);
                } else if (*tries >= 14) {
                    pollTimer->stop();
                    pollTimer->deleteLater();
                    btnLaunchJlc->setEnabled(true);
                    jlcOpStatus->setText(AppLang::tr("等待 CLI 就绪超时，请确认嘉立创 EDA 已完成启动后点击下方「重新检测嘉立创 CLI」。",
                                                     "Timed out waiting for JLCEDA Pro CLI; click Re-detect once the client finishes starting."));
                    dlg->adjustSize();
                }
            });
        });
        pollTimer->start();
    });

    QObject::connect(btnOpen3D, &QPushButton::clicked, dlg, [dlg, btnOpen3D, btnOrderPcb, jlcProgressBar, jlcOpStatus, curInfo, eprj3Path, isColorSilk, maskColorKey, finishKey, activeVisibleSessionId]() {
        if (!curInfo->isHalfOfflineOrOffline() || curInfo->exePath.isEmpty()) return;
        dlg->setProperty("jlcOpBusy", true);
        dlg->setProperty("jlcOp3dOk", QVariant());
        btnOpen3D->setEnabled(false);
        btnOrderPcb->setEnabled(false);
        jlcProgressBar->setRange(0, 100);
        jlcProgressBar->setValue(8);
        jlcProgressBar->show();
        jlcOpStatus->setStyleSheet(QStringLiteral(
            "QLabel { color: #d0d0d0; font-size: 12px; padding: 6px 8px; background: #232323; border: 1px solid #3a3a3a; border-radius: 5px; }"));
        jlcOpStatus->setText(AppLang::tr("正在通过嘉立创 CLI 导入工程并打开 3D 预览（本软件界面保持开启）...",
                                         "Importing project and opening 3D Preview in JLCEDA Pro..."));
        jlcOpStatus->show();
        dlg->adjustSize();

        JlcEdaCli::openIn3DPreviewAsync(
            curInfo->exePath,
            eprj3Path,
            *activeVisibleSessionId,
            isColorSilk,
            maskColorKey,
            finishKey,
            dlg,
            [jlcProgressBar, jlcOpStatus](int pct, const QString& msg) {
                jlcProgressBar->setValue(qBound(0, pct, 100));
                jlcOpStatus->setText(msg);
            },
            [dlg, btnOpen3D, btnOrderPcb, jlcProgressBar, jlcOpStatus, isColorSilk, activeVisibleSessionId](const JlcEdaCli::ActionResult& ar) {
                dlg->setProperty("jlcOpBusy", false);
                dlg->setProperty("jlcOp3dOk", ar.ok);
                dlg->setProperty("jlcSilkSyncedIn3D", ar.silkSyncedIn3D);
                dlg->setProperty("jlcOpError", ar.error);
                if (ar.ok && !ar.sessionId.isEmpty()) {
                    *activeVisibleSessionId = ar.sessionId;
                    dlg->setProperty("jlcSessionId", ar.sessionId);
                }
                btnOpen3D->setEnabled(true);
                btnOrderPcb->setEnabled(true);
                if (ar.ok) {
                    jlcProgressBar->setValue(100);
                    jlcOpStatus->setStyleSheet(QStringLiteral(
                        "QLabel { color: #a7d9b0; font-size: 12px; padding: 6px 8px; background: #242d26; border: 1px solid #354c3a; border-radius: 5px; }"));
                    QString extra;
                    if (isColorSilk) {
                        extra = ar.silkSyncedIn3D
                            ? AppLang::tr("<br>• 已自动将嘉立创 3D 预览的「丝印工艺」切换为<b>彩色丝印</b>。",
                                          "<br>• Automatically switched JLCEDA 3D Preview Silkscreen Technology to <b>Colorful Silk Screen</b>.")
                            : AppLang::tr("<br>• 提示：如嘉立创 3D 预览右侧仍显示「标准丝印」，请在右侧属性面板将「丝印工艺」改为<b>彩色丝印</b>。",
                                          "<br>• Tip: If JLCEDA 3D right panel still shows Standard Silk Screen, switch Silkscreen Technology to <b>Colorful Silk Screen</b>.");
                    }
                    jlcOpStatus->setText(AppLang::tr(
                        "✓ 已在嘉立创 EDA 专业版中导入工程并进入 3D 预览！本软件界面保持开启，你也可随时点击右侧按钮一键打样。%1",
                        "✓ Project opened in JLCEDA Pro 3D Preview! PCB_lightgraph remains open.%1").arg(extra));
                } else {
                    jlcProgressBar->hide();
                    jlcOpStatus->setStyleSheet(QStringLiteral(
                        "QLabel { color: #e6cc8a; font-size: 12px; padding: 6px 8px; background: #302b20; border: 1px solid #52462d; border-radius: 5px; }"));
                    jlcOpStatus->setText(AppLang::tr("导入或进入 3D 预览失败：%1", "Failed to open 3D Preview: %1").arg(ar.error));
                }
                jlcOpStatus->updateGeometry();
                dlg->adjustSize();
                QTimer::singleShot(0, dlg, [dlg]() { dlg->adjustSize(); });
            });
    });

    QObject::connect(btnOrderPcb, &QPushButton::clicked, dlg, [dlg, btnOpen3D, btnOrderPcb, jlcProgressBar, jlcOpStatus, curInfo, eprj3Path, isColorSilk, maskColorKey, maskDisplay, finishDisplay, activeVisibleSessionId]() {
        if (!curInfo->isHalfOfflineOrOffline() || curInfo->exePath.isEmpty()) return;

        // 下单前/下单页必选工艺核对提示
        const QString silkTextZh = (maskColorKey == QStringLiteral("白色")) ? QStringLiteral("黑色字符/丝印") : QStringLiteral("白色字符/丝印");
        const QString craftChecklistHtml = isColorSilk
            ? AppLang::tr(
                "<b style='color:#f2c97d;'>⚠ 下单网页必选核对：</b>一定一定要手动选中 <b>白色阻焊</b> + <b>沉金（ENIG）</b> + <b>彩色丝印（UV 彩印）</b>！",
                "<b style='color:#f2c97d;'>⚠ Order Page Checklist:</b> You MUST select <b>White Solder Mask</b> + <b>ENIG Gold</b> + <b>Colorful Silkscreen</b>!")
            : AppLang::tr(
                "<b style='color:#f2c97d;'>⚠ 下单网页必选核对：</b>一定一定要手动选中 <b>%1阻焊</b> + <b>%2</b> + <b>%3</b>！",
                "<b style='color:#f2c97d;'>⚠ Order Page Checklist:</b> You MUST select <b>%1 Solder Mask</b> + <b>%2</b> + matching silkscreen!")
                .arg(maskDisplay, finishDisplay, silkTextZh);

        // 彩色丝印：由于嘉立创 CLI 直达下单接口会静默卡住不弹确认框，直接打开并置顶嘉立创 EDA 的 PCB 编辑器界面，
        // 并弹出引导对话框指导用户在嘉立创菜单点击「导出 -> PCB/FPC 一键打样」。
        if (isColorSilk) {
            dlg->setProperty("jlcOpBusy", true);
            dlg->setProperty("jlcOpPcbOk", QVariant());
            btnOpen3D->setEnabled(false);
            btnOrderPcb->setEnabled(false);
            jlcProgressBar->setRange(0, 100);
            jlcProgressBar->setValue(10);
            jlcProgressBar->show();
            jlcOpStatus->setStyleSheet(QStringLiteral(
                "QLabel { color: #d0d0d0; font-size: 12px; padding: 6px 8px; background: #232323; border: 1px solid #3a3a3a; border-radius: 5px; }"));
            jlcOpStatus->setText(AppLang::tr("阶段 1/3：正在嘉立创 EDA 中打开 PCB 界面...",
                                             "Stage 1/3: Opening PCB editor in JLCEDA Pro..."));
            jlcOpStatus->show();
            dlg->adjustSize();

            JlcEdaCli::openInPcbEditorAsync(
                curInfo->exePath,
                eprj3Path,
                *activeVisibleSessionId,
                dlg,
                [jlcProgressBar, jlcOpStatus](int pct, const QString& msg) {
                    jlcProgressBar->setValue(qBound(0, pct, 100));
                    jlcOpStatus->setText(msg);
                },
                [dlg, btnOpen3D, btnOrderPcb, jlcProgressBar, jlcOpStatus, craftChecklistHtml, activeVisibleSessionId](const JlcEdaCli::ActionResult& ar) {
                    dlg->setProperty("jlcOpBusy", false);
                    dlg->setProperty("jlcOpPcbOk", ar.ok);
                    dlg->setProperty("jlcOpError", ar.error);
                    if (ar.ok && !ar.sessionId.isEmpty()) {
                        *activeVisibleSessionId = ar.sessionId;
                        dlg->setProperty("jlcSessionId", ar.sessionId);
                    }
                    btnOpen3D->setEnabled(true);
                    btnOrderPcb->setEnabled(true);
                    if (ar.ok) {
                        jlcProgressBar->setValue(100);
                        jlcOpStatus->setStyleSheet(QStringLiteral(
                            "QLabel { color: #a7d9b0; font-size: 12px; padding: 6px 8px; background: #242d26; border: 1px solid #354c3a; border-radius: 5px; }"));
                        jlcOpStatus->setText(AppLang::tr(
                            "✓ 已在嘉立创 EDA 专业版中打开 PCB 界面并置顶窗口！<br>"
                            "▶ <b>下单操作</b>：请在嘉立创 EDA 顶部菜单点击「<b>导出 → PCB/FPC 一键打样</b>」，"
                            "在弹出的彩色丝印提示中点「<b>是</b>」即可进入在线下单页。<br>%1",
                            "✓ PCB editor opened and brought to front in JLCEDA Pro!<br>"
                            "▶ <b>Next step</b>: Click <b>Export → One-click PCB/FPC Order</b> in JLCEDA Pro's top menu, "
                            "then click <b>Yes</b> on the colorful silkscreen prompt.<br>%1")
                            .arg(craftChecklistHtml));
                        jlcOpStatus->updateGeometry();
                        dlg->adjustSize();
                        QTimer::singleShot(0, dlg, [dlg]() { dlg->adjustSize(); });

                        if (qEnvironmentVariableIntValue("PCBLG_SKIP_ORDER_CONFIRM") != 1) {
                            QMessageBox guide(dlg);
                            guide.setIcon(QMessageBox::Information);
                            guide.setWindowTitle(AppLang::tr("彩色丝印打样引导", "Color Silkscreen PCB Order Guide"));
                            guide.setText(AppLang::tr(
                                "已在嘉立创 EDA 中为你打开本工程的 PCB 界面！\n\n"
                                "请按以下步骤完成彩色丝印 PCB 下单：\n"
                                "  1. 在嘉立创 EDA 顶部菜单依次点击：【导出 → PCB/FPC 一键打样】\n"
                                "  2. 弹出彩色丝印确认提示时，手动点击【是】生成彩色丝印生产文件\n"
                                "  3. 跳转进入在线下单网页后，务必手动改选以下三项工艺：\n"
                                "     • 阻焊颜色：白色（彩色丝印必须使用白色阻焊）\n"
                                "     • 表面处理工艺：沉金（ENIG）\n"
                                "     • 丝印工艺：彩色丝印（UV 彩印）\n\n"
                                "（注意：嘉立创默认会选中绿色阻焊 + 喷锡，务必手动改选上述三项后再下单！）",
                                "Your project's PCB view is now open in JLCEDA Pro!\n\n"
                                "Follow these steps to place your Color Silkscreen PCB order:\n"
                                "  1. In JLCEDA Pro's top menu, click: Export → PCB/FPC Order\n"
                                "  2. Click [Yes] when prompted to generate Colorful Silkscreen fabrication files\n"
                                "  3. On the JLCPCB web order page, manually select:\n"
                                "     • Solder Mask Color: White\n"
                                "     • Surface Finish: ENIG (Immersion Gold)\n"
                                "     • Silkscreen: Colorful Silkscreen\n\n"
                                "(Note: Defaults to Green mask + HASL — always verify before checkout!)"));
                            guide.addButton(AppLang::tr("我知道了", "Got It"), QMessageBox::AcceptRole);
                            guide.exec();
                        }
                    } else {
                        jlcProgressBar->hide();
                        jlcOpStatus->setStyleSheet(QStringLiteral(
                            "QLabel { color: #e6cc8a; font-size: 12px; padding: 6px 8px; background: #302b20; border: 1px solid #52462d; border-radius: 5px; }"));
                        jlcOpStatus->setText(AppLang::tr(
                            "打开嘉立创 EDA PCB 界面失败：%1",
                            "Failed to open PCB view in JLCEDA Pro: %1").arg(ar.error));
                        jlcOpStatus->updateGeometry();
                        dlg->adjustSize();
                        QTimer::singleShot(0, dlg, [dlg]() { dlg->adjustSize(); });
                    }
                });
            return;
        }

        // 普通/非彩印模式：保持一键直达在线 PCB 下单网页流程
        if (qEnvironmentVariableIntValue("PCBLG_SKIP_ORDER_CONFIRM") != 1) {
            QMessageBox warn(dlg);
            warn.setIcon(QMessageBox::Warning);
            warn.setWindowTitle(AppLang::tr("下单前工艺必选提醒", "Important Craft Selection Reminder"));
            warn.setText(AppLang::tr(
                "进入嘉立创在线 PCB 下单网页后，请一定一定要手动检查并选中与本软件一致的工艺：\n\n"
                "  1. 阻焊颜色：%1\n"
                "  2. 表面处理工艺：%2\n"
                "  3. 字符/丝印：%3\n\n"
                "注意：嘉立创一键打样接口默认会勾选「绿色阻焊 + 有铅喷锡」，请务必手动改选为上述工艺后再提交订单！",
                "On the JLCPCB online order page, you MUST manually select your matching PCB craft:\n\n"
                "  1. Solder Mask Color: %1\n"
                "  2. Surface Finish: %2\n\n"
                "Note: JLCEDA's order API defaults to Green mask + HASL. Always verify before checkout!")
                .arg(maskDisplay, finishDisplay, silkTextZh));
            QPushButton* goBtn = warn.addButton(AppLang::tr("我已知晓，一键跳转下单页", "Got It — Proceed to Order Page"), QMessageBox::AcceptRole);
            warn.addButton(AppLang::tr("取消", "Cancel"), QMessageBox::RejectRole);
            warn.setDefaultButton(goBtn);
            warn.exec();
            if (warn.clickedButton() != goBtn) {
                return;
            }
        }

        dlg->setProperty("jlcOpBusy", true);
        dlg->setProperty("jlcOpOrderOk", QVariant());
        dlg->setProperty("jlcOrderUrl", QString());
        btnOpen3D->setEnabled(false);
        btnOrderPcb->setEnabled(false);
        jlcProgressBar->setRange(0, 100);
        jlcProgressBar->setValue(5);
        jlcProgressBar->show();
        jlcOpStatus->setStyleSheet(QStringLiteral(
            "QLabel { color: #d0d0d0; font-size: 12px; padding: 6px 8px; background: #232323; border: 1px solid #3a3a3a; border-radius: 5px; }"));
        jlcOpStatus->setText(AppLang::tr("阶段 1/4：正在准备调用嘉立创原生 Gerber 与一键 PCB 打样接口...",
                                         "Stage 1/4: Preparing JLCEDA native Gerber & One-Click PCB Order API..."));
        jlcOpStatus->show();
        dlg->adjustSize();

        JlcEdaCli::orderPcbOneClickAsync(
            curInfo->exePath,
            eprj3Path,
            *activeVisibleSessionId,
            isColorSilk,
            dlg,
            [jlcProgressBar, jlcOpStatus](int pct, const QString& msg) {
                jlcProgressBar->setValue(qBound(0, pct, 100));
                jlcOpStatus->setText(msg);
            },
            [dlg, btnOpen3D, btnOrderPcb, jlcProgressBar, jlcOpStatus, craftChecklistHtml](const JlcEdaCli::ActionResult& ar) {
                dlg->setProperty("jlcOpBusy", false);
                dlg->setProperty("jlcOpOrderOk", ar.ok);
                dlg->setProperty("jlcOrderUrl", ar.orderUrl);
                dlg->setProperty("jlcSwitchedMode", ar.switchedModeForOrder);
                dlg->setProperty("jlcAutoConfirmedColorSilk", ar.autoConfirmedColorSilk);
                dlg->setProperty("jlcOpError", ar.error);
                btnOpen3D->setEnabled(true);
                btnOrderPcb->setEnabled(true);
                if (ar.ok && !ar.orderUrl.isEmpty()) {
                    jlcProgressBar->setValue(100);
                    if (qEnvironmentVariableIntValue("PCBLG_SUPPRESS_BROWSER_OPEN") != 1) {
                        QDesktopServices::openUrl(QUrl(ar.orderUrl));
                    }
                    jlcOpStatus->setStyleSheet(QStringLiteral(
                        "QLabel { color: #a7d9b0; font-size: 12px; padding: 6px 8px; background: #242d26; border: 1px solid #354c3a; border-radius: 5px; }"));
                    QString notes;
                    if (ar.switchedModeForOrder) {
                        notes += AppLang::tr("（已自动临时切半离线获取链接并恢复原模式）", " (auto-switched to HALF_OFFLINE and restored)");
                    }
                    if (ar.autoConfirmedColorSilk) {
                        notes += AppLang::tr("（已自动确认生成彩色丝印制造文件）", " (auto-confirmed colorful silkscreen files)");
                    }
                    jlcOpStatus->setText(AppLang::tr(
                        "✓ 已在默认浏览器中直达嘉立创在线 PCB 下单网页！%1<br>%2<br>若浏览器未自动弹出，可点击：<a style='color:#9ecbff;' href='%3'>%3</a>",
                        "✓ Opened JLCPCB online order page in your browser!%1<br>%2<br>Direct link: <a style='color:#9ecbff;' href='%3'>%3</a>")
                        .arg(notes, craftChecklistHtml, ar.orderUrl.toHtmlEscaped()));
                } else {
                    jlcProgressBar->hide();
                    jlcOpStatus->setStyleSheet(QStringLiteral(
                        "QLabel { color: #e6cc8a; font-size: 12px; padding: 6px 8px; background: #302b20; border: 1px solid #52462d; border-radius: 5px; }"));
                    jlcOpStatus->setText(AppLang::tr(
                        "一键 PCB 打样未能跳转：%1",
                        "One-click PCB order failed: %1").arg(ar.error));
                }
                jlcOpStatus->updateGeometry();
                dlg->adjustSize();
                QTimer::singleShot(0, dlg, [dlg]() { dlg->adjustSize(); });
            });
    });

    // 底部按钮栏
    auto *bottomRow = new QHBoxLayout;
    bottomRow->setSpacing(8);
    auto *btnOpenFolder = new QPushButton(AppLang::tr("打开所在文件夹", "Open Folder"), dlg);
    auto *btnRedetect = new QPushButton(AppLang::tr("重新检测嘉立创 CLI", "Re-detect CLI"), dlg);
    auto *btnClose = new QPushButton(AppLang::tr("关闭", "Close"), dlg);
    bottomRow->addWidget(btnOpenFolder);
    bottomRow->addWidget(btnRedetect);
    bottomRow->addStretch(1);
    bottomRow->addWidget(btnClose);
    root->addLayout(bottomRow);

    QObject::connect(btnOpenFolder, &QPushButton::clicked, dlg, [projectDir]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(projectDir));
    });
    QObject::connect(btnRedetect, &QPushButton::clicked, dlg, [dlg, jlcStatusLbl, applyModeInfo]() {
        jlcStatusLbl->setText(AppLang::tr("正在重新检测嘉立创 CLI...", "Re-detecting JLCEDA CLI..."));
        JlcEdaCli::detectModeAsync(dlg, applyModeInfo);
    });
    QObject::connect(btnClose, &QPushButton::clicked, dlg, &QDialog::accept);

    dlg->adjustSize();
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

void MainWindow::exportLayers() {
    if (processedOrigin.isNull()) return;

    QString d = QFileDialog::getExistingDirectory(this, AppLang::tr("选择导出目录", "Select Export Directory"));
    if (d.isEmpty()) return;

    const bool success = exportAllLayersToDirectory(d);

    if (success) {
        QString msg = isDoubleSidedMode()
            ? (isColorSilkMode()
                ? AppLang::tr("双面艺术画 6 层图纸已导出（正反丝印为彩色原图 PNG）。",
                              "Double-sided 6 layers exported (Top/Bottom silkscreens saved as full-color PNGs).")
                : AppLang::tr("双面艺术画 6 层图纸（正反铜层/阻焊/丝印）已导出。",
                              "Double-sided 6 layers (Top/Bottom Copper, Mask, Silk) exported."))
            : (isColorSilkMode()
                ? AppLang::tr("图纸已导出（顶层丝印为彩色原图 PNG，灯条参考图为透明底色）。",
                              "Layers exported (Top Silk saved as full-color PNG; LED reference has transparent background).")
                : AppLang::tr("图纸已导出，灯条参考图为透明底色。",
                              "Layers exported. LED reference layer has a transparent background."));
        if (currentBoardShape().isActive()) {
            msg += AppLang::tr("\n同时已导出矢量板框与开孔文件：板框与开孔(Board_Outline).dxf 与参考图 PNG。",
                               "\nVector board outline & hole files also exported: 板框与开孔(Board_Outline).dxf and reference PNG.");
        }
        QMessageBox::information(this, AppLang::tr("导出成功", "Export Succeeded"), msg);

        // 求 star 弹窗：导出成功后引导用户去 GitHub 支持
        QMessageBox starBox(this);
        starBox.setIcon(QMessageBox::Question);
        starBox.setWindowTitle(AppLang::tr("导出成功 🎉", "Export Succeeded 🎉"));
        starBox.setText(AppLang::tr(
            "图纸已成功导出！\n\n"
            "如果「%1」帮到了你，\n"
            "欢迎到 GitHub 点一个 Star 支持作者 ⭐\n\n"
            "%2",
            "Layers exported successfully!\n\n"
            "If %1 helped you,\n"
            "please consider giving it a Star on GitHub ⭐\n\n"
            "%2").arg(AppInfo::name(), AppInfo::githubUrl()));
        QPushButton *starBtn = starBox.addButton(AppLang::tr("去 GitHub 点个 Star ⭐", "Star on GitHub ⭐"), QMessageBox::AcceptRole);
        starBox.addButton(AppLang::tr("下次再说", "Maybe Later"), QMessageBox::RejectRole);
        starBox.exec();
        if (starBox.clickedButton() == starBtn) {
            QDesktopServices::openUrl(QUrl(AppInfo::githubUrl()));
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
    const QImage active2D = current2DDisplayComposite();
    if (!active2D.isNull()) {
        clampPreviewPan();
        updateCompositePreview(active2D);
    } else if (!processedOrigin.isNull()) {
        updateProcess();
    }

    // 窗口尺寸变化只重绘当前可见阶段，不触发新的图像处理。
    for (auto it = m_layerPreviewKeys.constBegin(); it != m_layerPreviewKeys.constEnd(); ++it) {
        QLabel* lbl = it.key();
        const QString key = it.value();
        if (lbl && lbl->isVisible() && m_previewLayers.contains(key)) {
            updateLayerPreview(lbl, m_previewLayers[key], m_layerPreviewStates[lbl]);
        }
    }
    if (m_tutorial && m_tutorial->isActive()) {
        m_tutorial->refreshGeometryAndStatus();
    }
}

void MainWindow::showEvent(QShowEvent *event) {
    QMainWindow::showEvent(event);
    if (m_firstShowHandled) return;
    m_firstShowHandled = true;

    const bool skipWelcome = (qEnvironmentVariableIntValue("PCBLG_SKIP_WELCOME") == 1);
    const bool skipTutorial = (qEnvironmentVariableIntValue("PCBLG_SKIP_TUTORIAL") == 1);
    const bool needWelcome = !skipWelcome && QSettings().value(QStringLiteral("ui/showWelcome"), true).toBool();
    const bool needTutorial = !skipTutorial && !TutorialGuideController::isFirstRunCompleted();
    if (!needWelcome && !needTutorial) return;

    QTimer::singleShot(280, this, [this, needWelcome, needTutorial]() {
        if (!isVisible()) return;
        if (needWelcome) {
            showWelcomeDialog(false);
        }
        if (!isVisible()) return;
        if (needTutorial && !TutorialGuideController::isFirstRunCompleted()) {
            // 首次自动弹出时即记录已展示，确保“只出现第一次”，并锁定为“透光艺术画 + 普通丝印”
            TutorialGuideController::setFirstRunCompleted(true);
            startTutorial(true, 0, true);
        }
    });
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
    if (m_renderBackendIndex == 1) {
        // 仅 CPU 模式不会再调用 GPU 渲染，及时释放大图留下的显存缓冲。
        GpuRenderBackend::instance().releaseCaches();
    }
    for (int i = 0; i < m_renderBackendActions.size(); ++i) {
        if (m_renderBackendActions[i]) m_renderBackendActions[i]->setChecked(i == m_renderBackendIndex);
    }
    if (!m_origin.isNull() && !m_isApplyingArgs) updateProcess();
}
