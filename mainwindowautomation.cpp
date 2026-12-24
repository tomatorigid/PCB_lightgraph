#include "mainwindow.h"
#include "pcb3dpreviewwidget.h"
#include "backlightcircuit.h"
#include "tutorialguide.h"
#include "gpurenderbackend.h"
#include "automationui.h"
#include "mcpserver.h"
#include "jlcedacli.h"
#include <QApplication>
#include <QBuffer>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QVariantAnimation>
#include <QMouseEvent>
#include <QImageReader>
#include <QMenu>
#include <QTimer>
#include <QThread>
#include <QFileInfo>
#include <QDir>
#include <QStatusBar>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSet>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <cmath>

namespace {
QJsonObject failure(const QString& text) { return {{"ok", false}, {"error", text}}; }
QJsonObject dimensions(const QSize& s) { return {{"width", s.width()}, {"height", s.height()}}; }
QRectF previewRect(QLabel* label, const QSize& size, double zoom, QPointF pan) {
    const double fit = qMin(double(label->width()) / size.width(), double(label->height()) / size.height());
    const QSizeF drawn(size.width()*fit*zoom, size.height()*fit*zoom);
    return QRectF(QPointF((label->width()-drawn.width())/2, (label->height()-drawn.height())/2)+pan, drawn);
}
}

void MainWindow::setupAutomation() {
    setObjectName(QStringLiteral("workbench"));
    if (m_btnPreview2D) m_btnPreview2D->setObjectName(QStringLiteral("previewMode2D"));
    if (m_btnPreview3D) m_btnPreview3D->setObjectName(QStringLiteral("previewMode3D"));
    if (m_btnSideFront) m_btnSideFront->setObjectName(QStringLiteral("previewSideFront"));
    if (m_btnSideBack) m_btnSideBack->setObjectName(QStringLiteral("previewSideBack"));
    if (m_btn3DReset) m_btn3DReset->setObjectName(QStringLiteral("preview3DReset"));
    if (m_btn3DLighting) m_btn3DLighting->setObjectName(QStringLiteral("btn3DLighting"));
    if (m_pcb3dWidget) m_pcb3dWidget->setObjectName(QStringLiteral("preview.3d"));
    if (combo_artMode) combo_artMode->setObjectName(QStringLiteral("artMode"));
    if (combo_silkMode) combo_silkMode->setObjectName(QStringLiteral("silkMode"));
    if (m_btnReplaceBackImage) m_btnReplaceBackImage->setObjectName(QStringLiteral("replaceBackImage"));
    if (m_groupBoardShape) m_groupBoardShape->setObjectName(QStringLiteral("groupBoardShape"));
    if (m_btnEditCrop) m_btnEditCrop->setObjectName(QStringLiteral("btnEditCrop"));
    if (s_cornerRadius) s_cornerRadius->setObjectName(QStringLiteral("cornerRadius"));
    if (check_holeEnable) check_holeEnable->setObjectName(QStringLiteral("holeEnable"));
    if (combo_holeShape) combo_holeShape->setObjectName(QStringLiteral("holeShape"));
    if (combo_holePreset) combo_holePreset->setObjectName(QStringLiteral("holePreset"));
    if (s_holePosX) s_holePosX->setObjectName(QStringLiteral("holePosX"));
    if (s_holePosY) s_holePosY->setObjectName(QStringLiteral("holePosY"));
    if (s_holeDiameter) s_holeDiameter->setObjectName(QStringLiteral("holeDiameter"));
    if (s_holeSlotLength) s_holeSlotLength->setObjectName(QStringLiteral("holeSlotLength"));
    if (check_holeExternalTab) check_holeExternalTab->setObjectName(QStringLiteral("holeExternalTab"));
    if (check_holeMetalRing) check_holeMetalRing->setObjectName(QStringLiteral("holeMetalRing"));
    if (s_holeRingWidth) s_holeRingWidth->setObjectName(QStringLiteral("holeRingWidth"));
    combo_surfaceFinish->setObjectName(QStringLiteral("surfaceFinish"));
    combo_maskColor->setObjectName(QStringLiteral("maskColor"));
    l_composite->setObjectName(QStringLiteral("preview.composite"));
    s_gold->setObjectName(QStringLiteral("goldThreshold"));
    s_silk->setObjectName(QStringLiteral("silkThreshold"));
    s_trans->setObjectName(QStringLiteral("transThreshold"));
    if (s_copperDepth) s_copperDepth->setObjectName(QStringLiteral("copperDepthThreshold"));
    s_speckArea->setObjectName(QStringLiteral("speckMinArea"));
    check_speckEnable->setObjectName(QStringLiteral("speckEnable"));
    if (s_edgeSpeckArea) s_edgeSpeckArea->setObjectName(QStringLiteral("edgeSpeckMinArea"));
    if (check_edgeSpeckEnable) check_edgeSpeckEnable->setObjectName(QStringLiteral("edgeSpeckEnable"));
    check_expandPreviews->setObjectName(QStringLiteral("expandPreviews"));
    if (s_edgeSmooth) s_edgeSmooth->setObjectName(QStringLiteral("edgeSmoothRadius"));
    if (radio_edgeStroke) radio_edgeStroke->setObjectName(QStringLiteral("edgeStroke"));
    if (radio_edgeEnhance) radio_edgeEnhance->setObjectName(QStringLiteral("edgeEnhance"));
    if (s_edgeThresh) s_edgeThresh->setObjectName(QStringLiteral("edgeStrongThreshold"));
    if (s_edgeThreshMax) s_edgeThreshMax->setObjectName(QStringLiteral("edgeWeakThreshold"));
    if (check_useMetalEdge) check_useMetalEdge->setObjectName(QStringLiteral("useMetalEdge"));
    if (check_exposeMetalEdge) check_exposeMetalEdge->setObjectName(QStringLiteral("exposeMetalEdge"));
    if (s_edgeWidth) s_edgeWidth->setObjectName(QStringLiteral("edgeWidth"));
    if (check_globalMesh) check_globalMesh->setObjectName(QStringLiteral("globalMeshEnable"));
    if (combo_globalMeshShape) combo_globalMeshShape->setObjectName(QStringLiteral("globalMeshShape"));
    if (combo_globalMeshArrangement) combo_globalMeshArrangement->setObjectName(QStringLiteral("globalMeshArrangement"));
    if (combo_globalMeshPolarity) combo_globalMeshPolarity->setObjectName(QStringLiteral("globalMeshPolarity"));
    if (s_globalMeshPitch) s_globalMeshPitch->setObjectName(QStringLiteral("globalMeshPitch"));
    if (s_globalMeshAngle) s_globalMeshAngle->setObjectName(QStringLiteral("globalMeshAngle"));
    if (s_globalMeshJitter) s_globalMeshJitter->setObjectName(QStringLiteral("globalMeshJitter"));
    if (s_globalMeshGrayMin) s_globalMeshGrayMin->setObjectName(QStringLiteral("globalMeshGrayMin"));
    if (s_globalMeshGrayMax) s_globalMeshGrayMax->setObjectName(QStringLiteral("globalMeshGrayMax"));
    if (s_globalMeshVariation) s_globalMeshVariation->setObjectName(QStringLiteral("globalMeshVariation"));
    if (m_meshExclude) m_meshExclude->setObjectName(QStringLiteral("local_meshExclude"));
    if (m_meshEnabled) m_meshEnabled->setObjectName(QStringLiteral("local_meshEnable"));
    if (m_meshShape) m_meshShape->setObjectName(QStringLiteral("local_meshShape"));
    if (m_meshArrangement) m_meshArrangement->setObjectName(QStringLiteral("local_meshArrangement"));
    if (m_meshPolarity) m_meshPolarity->setObjectName(QStringLiteral("local_meshPolarity"));
    if (m_meshPitch) m_meshPitch->setObjectName(QStringLiteral("local_meshPitch"));
    if (m_meshAngle) m_meshAngle->setObjectName(QStringLiteral("local_meshAngle"));
    if (m_meshJitter) m_meshJitter->setObjectName(QStringLiteral("local_meshJitter"));
    if (m_meshGrayMin) m_meshGrayMin->setObjectName(QStringLiteral("local_meshGrayMin"));
    if (m_meshGrayMax) m_meshGrayMax->setObjectName(QStringLiteral("local_meshGrayMax"));
    if (m_meshVariation) m_meshVariation->setObjectName(QStringLiteral("local_meshVariation"));
    for (auto it = m_collapsibleGroups.begin(); it != m_collapsibleGroups.end(); ++it) {
        it.key()->setProperty("automationContent", QVariant::fromValue(static_cast<QObject*>(it.value())));
        it.value()->setProperty("automationExpanded", !it.value()->isHidden());
        if (m_groupToggleCheckbox.contains(it.key()))
            it.key()->setProperty("automationToggle", QVariant::fromValue(static_cast<QObject*>(m_groupToggleCheckbox.value(it.key()))));
    }
    for (auto it = m_layerPreviewKeys.begin(); it != m_layerPreviewKeys.end(); ++it)
        it.key()->setObjectName(QStringLiteral("preview.")+it.value());
    if (action_antialias) action_antialias->setObjectName(QStringLiteral("antialiasDisplay"));
    if (action_compatMode) action_compatMode->setObjectName(QStringLiteral("improveCompatibility"));
    if (action_mcpSettings) action_mcpSettings->setObjectName(QStringLiteral("mcpSettingsOpen"));
    if (btn_exportEprj3) btn_exportEprj3->setObjectName(QStringLiteral("btnExportEprj3"));
    if (action_exportEprj3) action_exportEprj3->setObjectName(QStringLiteral("actionExportEprj3"));
    if (m_tutorialAction) m_tutorialAction->setObjectName(QStringLiteral("actionTutorial"));
    if (m_tutorialColorDoubleAction) m_tutorialColorDoubleAction->setObjectName(QStringLiteral("actionTutorialColorDouble"));
    if (m_3dLightingAction) m_3dLightingAction->setObjectName(QStringLiteral("action3DLighting"));
    if (m_btnAutoLed) m_btnAutoLed->setObjectName(QStringLiteral("btnAutoLed"));
    if (check_lightEnable) check_lightEnable->setObjectName(QStringLiteral("lightEnable"));
    if (s_autoSense) s_autoSense->setObjectName(QStringLiteral("autoLedSense"));
    if (m_groupBacklightAssembly) m_groupBacklightAssembly->setObjectName(QStringLiteral("groupBacklightAssembly"));
    if (check_blAssemblyEnable) check_blAssemblyEnable->setObjectName(QStringLiteral("backlightAssemblyEnable"));
    if (check_blShow3DDriver) check_blShow3DDriver->setObjectName(QStringLiteral("blShow3DDriver"));
    if (check_blLinkRadius) check_blLinkRadius->setObjectName(QStringLiteral("blLinkRadius"));
    if (combo_blStandoffSpec) combo_blStandoffSpec->setObjectName(QStringLiteral("blStandoffSpec"));
    if (combo_blStandoffCount) combo_blStandoffCount->setObjectName(QStringLiteral("blStandoffCount"));
    if (s_blStandoffHeight) s_blStandoffHeight->setObjectName(QStringLiteral("blStandoffHeightMm"));
    if (combo_blDriverMaskColor) combo_blDriverMaskColor->setObjectName(QStringLiteral("blDriverMaskColor"));
    if (combo_blLightSource) combo_blLightSource->setObjectName(QStringLiteral("blLightSourceMode"));
    if (combo_blSmdPackage) combo_blSmdPackage->setObjectName(QStringLiteral("blSmdPackage"));
    if (check_blFil26) check_blFil26->setObjectName(QStringLiteral("blAllowFil26"));
    if (check_blFil38) check_blFil38->setObjectName(QStringLiteral("blAllowFil38"));
    if (check_blFil53) check_blFil53->setObjectName(QStringLiteral("blAllowFil53"));
    if (combo_blFixedColor) combo_blFixedColor->setObjectName(QStringLiteral("blFixedColor"));
    if (s_blLedCount) s_blLedCount->setObjectName(QStringLiteral("blLedCount"));
    if (m_btnBlAutoLayout) m_btnBlAutoLayout->setObjectName(QStringLiteral("btnBlAutoLayout"));
    if (m_btnBlSimulate) m_btnBlSimulate->setObjectName(QStringLiteral("btnBlSimulate"));
    if (combo_blPowerMode) combo_blPowerMode->setObjectName(QStringLiteral("blPowerMode"));
    if (combo_blChargerIc) combo_blChargerIc->setObjectName(QStringLiteral("blChargerIc"));
    if (combo_blBatteryConn) combo_blBatteryConn->setObjectName(QStringLiteral("blBatteryConn"));
    if (check_blBatProt) check_blBatProt->setObjectName(QStringLiteral("blBatProtection"));
    if (combo_blControlMode) combo_blControlMode->setObjectName(QStringLiteral("blControlMode"));
    if (combo_blDimmerIc) combo_blDimmerIc->setObjectName(QStringLiteral("blDimmerIc"));
    if (combo_blPassivePkg) combo_blPassivePkg->setObjectName(QStringLiteral("blPassivePackage"));
    if (combo_blUsbEdge) combo_blUsbEdge->setObjectName(QStringLiteral("blUsbEdge"));
    if (s_blUsbPos) s_blUsbPos->setObjectName(QStringLiteral("blUsbPosPct"));
    if (combo_blCtrlEdge) combo_blCtrlEdge->setObjectName(QStringLiteral("blControlEdge"));
    if (s_blCtrlPos) s_blCtrlPos->setObjectName(QStringLiteral("blControlPosPct"));
    if (combo_blPanelize) combo_blPanelize->setObjectName(QStringLiteral("blPanelizeMode"));
    m_automationUi = new AutomationUi(this);
    m_mcpServer = new McpServer(this);
    configureMcp();
}

void MainWindow::configureMcp()
{
    QSettings settings;
    bool enabled = settings.value(QStringLiteral("mcp/enabled"), true).toBool();
    int port = settings.value(QStringLiteral("mcp/port"), 18765).toInt();
    bool valid = false;
    const int envPort = qEnvironmentVariableIntValue("PCBLG_MCP_PORT", &valid);
    if (valid && envPort >= 1 && envPort <= 65535) port = envPort;
    if (qEnvironmentVariableIsSet("PCBLG_MCP_DISABLE")) enabled = false;
    m_mcpEnabled = enabled;
    m_mcpPort = (port >= 1 && port <= 65535) ? port : 18765;
    applyMcpState();
}

void MainWindow::applyMcpState()
{
    if (!m_mcpServer) return;
    if (!m_mcpEnabled) {
        m_mcpServer->stop();
        return;
    }
    m_mcpServer->start(quint16(m_mcpPort), [this](const QString& name, const QJsonObject& args) {
        QJsonObject result = automationCall(name, args);
        if (result.contains("content")) return result;
        return QJsonObject{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact))}}}},
            {"isError", !result.value("ok").toBool(true)}};
    });
}

QString MainWindow::mcpStatusText() const
{
    if (!m_mcpServer) return AppLang::tr("未初始化", "Uninitialized");
    if (!m_mcpServer->isListening()) {
        const QString detail = m_mcpServer->lastError();
        return detail.isEmpty()
            ? AppLang::tr("已停止", "Stopped")
            : AppLang::tr("已停止（%1）", "Stopped (%1)").arg(detail);
    }
    return AppLang::tr("监听中：http://127.0.0.1:%1/mcp　当前连接 %2",
                       "Listening: http://127.0.0.1:%1/mcp  Connections: %2")
        .arg(m_mcpServer->port()).arg(m_mcpServer->connectionCount());
}

void MainWindow::showMcpSettings()
{
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("mcpSettings"));
    dialog.setWindowTitle(AppLang::tr("MCP 服务设置", "MCP Server Settings"));
    auto layout = new QVBoxLayout(&dialog);

    auto enable = new QCheckBox(AppLang::tr("启用 MCP 服务", "Enable MCP Server"), &dialog);
    enable->setObjectName(QStringLiteral("mcpEnable"));
    enable->setChecked(m_mcpEnabled);
    enable->setToolTip(AppLang::tr("关闭后立即停止监听，已连接的客户端会断开。",
                                   "Stops listening immediately and disconnects active clients."));
    layout->addWidget(enable);

    auto portRow = new QWidget(&dialog);
    auto portLayout = new QHBoxLayout(portRow);
    portLayout->setContentsMargins(0, 0, 0, 0);
    portLayout->addWidget(new QLabel(AppLang::tr("端口：", "Port:"), portRow));
    auto port = new QSpinBox(portRow);
    port->setObjectName(QStringLiteral("mcpPort"));
    port->setRange(1, 65535);
    port->setValue(m_mcpPort);
    portLayout->addWidget(port);
    layout->addWidget(portRow);

    auto status = new QLabel(&dialog);
    status->setObjectName(QStringLiteral("mcpStatus"));
    status->setWordWrap(true);
    status->setText(mcpStatusText());
    layout->addWidget(status);

    auto hint = new QLabel(AppLang::tr("MCP 仅监听本机回环地址，供本地客户端调用。端口被占用时状态会显示原因。",
                                       "MCP listens only on localhost loopback for local clients. Port conflicts are shown in status."), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto buttons = new QHBoxLayout;
    auto apply = new QPushButton(AppLang::tr("应用", "Apply"), &dialog);
    apply->setObjectName(QStringLiteral("mcpApply"));
    auto copy = new QPushButton(AppLang::tr("复制地址", "Copy URL"), &dialog);
    copy->setObjectName(QStringLiteral("mcpCopyAddress"));
    auto close = new QPushButton(AppLang::tr("关闭", "Close"), &dialog);
    close->setObjectName(QStringLiteral("mcpClose"));
    buttons->addWidget(apply);
    buttons->addWidget(copy);
    buttons->addStretch();
    buttons->addWidget(close);
    layout->addLayout(buttons);

    auto timer = new QTimer(&dialog);
    timer->setInterval(500);
    connect(timer, &QTimer::timeout, &dialog, [this, status]() { status->setText(mcpStatusText()); });
    timer->start();

    QSettings settings;
    connect(apply, &QPushButton::clicked, &dialog, [this, enable, port, status, &settings]() {
        m_mcpEnabled = enable->isChecked();
        m_mcpPort = port->value();
        settings.setValue(QStringLiteral("mcp/enabled"), m_mcpEnabled);
        settings.setValue(QStringLiteral("mcp/port"), m_mcpPort);
        applyMcpState();
        status->setText(mcpStatusText());
    });
    connect(copy, &QPushButton::clicked, &dialog, [this, enable, port]() {
        QApplication::clipboard()->setText(QStringLiteral("http://127.0.0.1:%1/mcp").arg(port->value()));
        Q_UNUSED(enable)
    });
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(enable, &QCheckBox::toggled, &dialog, [port](bool on) { port->setEnabled(on); });
    port->setEnabled(enable->isChecked());
    dialog.exec();
}

void MainWindow::automationSetExpanded(QObject* object, bool expanded) {
    QGroupBox* group = qobject_cast<QGroupBox*>(object);
    if (!group || !m_collapsibleGroups.contains(group)) return;
    if (QCheckBox* toggle = m_groupToggleCheckbox.value(group)) toggle->setChecked(expanded);
    else toggleContent(m_collapsibleGroups.value(group), expanded);
}

QLabel* MainWindow::automationPreviewLabel(const QString& view) const {
    if (view.isEmpty() || view.compare(QStringLiteral("composite"), Qt::CaseInsensitive) == 0) return l_composite;
    for (auto it = m_layerPreviewKeys.begin(); it != m_layerPreviewKeys.end(); ++it)
        if (it.value() == view) return it.key();
    // 允许 top_copper / TopCopper / preview.Top_Copper 等写法。
    auto normalize = [](const QString& text) {
        QString out = text.toLower();
        out.remove(QLatin1Char('_')).remove(QLatin1Char('-')).remove(QLatin1Char(' ')).remove(QLatin1Char('.'));
        if (out.startsWith(QStringLiteral("preview"))) out.remove(0, 7);
        return out;
    };
    const QString wanted = normalize(view);
    for (auto it = m_layerPreviewKeys.begin(); it != m_layerPreviewKeys.end(); ++it)
        if (normalize(it.value()) == wanted) return it.key();
    return nullptr;
}

QJsonObject MainWindow::automationPreviewState(const QString& view) const {
    if (view.compare(QStringLiteral("3d"), Qt::CaseInsensitive) == 0
        || ((view.isEmpty() || view.compare(QStringLiteral("composite"), Qt::CaseInsensitive) == 0)
            && m_previewMode == PreviewMode::Mode3D && m_pcb3dWidget)) {
        return QJsonObject{
            {"ok", true}, {"view", QStringLiteral("3d")},
            {"previewMode", QStringLiteral("3d")},
            {"previewSide", m_previewSide == BoardSide::Back ? QStringLiteral("back") : QStringLiteral("front")},
            {"sourceSize", dimensions(m_origin.size())},
            {"viewport", dimensions(m_pcb3dWidget ? m_pcb3dWidget->size() : QSize())},
            {"visible", m_pcb3dWidget && m_pcb3dWidget->isVisible()},
            {"hasBoard", m_pcb3dWidget && m_pcb3dWidget->hasBoard()},
            {"yaw", m_pcb3dWidget ? double(m_pcb3dWidget->yaw()) : 0.0},
            {"pitch", m_pcb3dWidget ? double(m_pcb3dWidget->pitch()) : 0.0},
            {"distance", m_pcb3dWidget ? double(m_pcb3dWidget->distance()) : 0.0}
        };
    }
    QLabel* label = automationPreviewLabel(view);
    if (!label) return failure(QStringLiteral("Unknown preview"));
    const QImage image = label == l_composite ? current2DDisplayComposite() : m_previewLayers.value(m_layerPreviewKeys.value(label));
    const double zoom = label == l_composite ? m_previewZoom : m_layerPreviewStates.value(label).zoom;
    const QPointF pan = label == l_composite ? m_previewPan : m_layerPreviewStates.value(label).pan;
    QJsonObject result{{"ok", true}, {"view", view}, {"sourceSize", dimensions(m_origin.size())},
        {"renderSize", dimensions(image.size())}, {"viewport", dimensions(label->size())},
        {"visible", label->isVisible()}, {"zoom", zoom}, {"panX", pan.x()}, {"panY", pan.y()},
        {"animating", !m_previewAnimations.value(label).isNull()}};
    if (!image.isNull()) {
        const QRectF rect = previewRect(label, image.size(), zoom, pan);
        result["imageRect"] = QJsonObject{{"x",rect.x()},{"y",rect.y()},{"width",rect.width()},{"height",rect.height()}};
        // 画面到底有几种颜色：关掉抗锯齿显示时，合成图应当只有固定几色（除灯光外 5 色）。
        QSet<QRgb> colors;
        for (int y = 0; y < image.height(); ++y) {
            const QRgb* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x) colors.insert(line[x] | 0xff000000u);
        }
        QList<QRgb> sorted = colors.values();
        std::sort(sorted.begin(), sorted.end());
        QJsonArray palette;
        for (int i = 0; i < sorted.size() && i < 12; ++i)
            palette.append(QString::number(qRed(sorted.at(i)), 16).rightJustified(2, '0')
                + QString::number(qGreen(sorted.at(i)), 16).rightJustified(2, '0')
                + QString::number(qBlue(sorted.at(i)), 16).rightJustified(2, '0'));
        result["colorCount"] = colors.size();
        result["palette"] = palette;
    }
    return result;
}

QJsonObject MainWindow::automationCall(const QString& name, const QJsonObject& args) {
    // 重入闸门：某些 handler（截图/教程控制）会调用 QApplication::processEvents，
    // 期间另一条 MCP 请求可能被派发并在当前 handler 栈内执行，改写工程状态导致结果错乱。
    // 嵌套调用直接返回 busy，由调用方稍后重试。
    if (m_automationInCall) {
        const QJsonObject busy = failure(QStringLiteral("Automation busy: nested call rejected while another call is in progress"));
        // 测试探针：仅 PCBLG_TEST_NESTED_CALL 时记录，证明闸门确实拦下了嵌套调用。
        if (qEnvironmentVariableIsSet("PCBLG_TEST_NESTED_CALL")) {
            m_nestedProbe = QJsonObject{{"rejected", true}, {"error", busy.value(QStringLiteral("error"))}};
        }
        return busy;
    }
    struct AutomationReentryGuard {
        bool *flag;
        explicit AutomationReentryGuard(bool *f) : flag(f) { *flag = true; }
        ~AutomationReentryGuard() { *flag = false; }
    } reentryGuard(&m_automationInCall);
    struct DialogSuppressGuard {
        bool *flag;
        bool previous;
        explicit DialogSuppressGuard(bool *f) : flag(f), previous(*f) { *flag = true; }
        ~DialogSuppressGuard() { *flag = previous; }
    } dialogSuppressGuard(&m_automationSuppressDialogs);
    // 测试探针（仅显式设置 PCBLG_TEST_NESTED_CALL 时生效）：在最外层调用置位后主动发起一次
    // 嵌套调用，模拟 processEvents 期间被派发的第二个请求，验证闸门返回 busy 且不改写状态。
    // 正常使用不设置该变量，行为不变。
    if (qEnvironmentVariableIsSet("PCBLG_TEST_NESTED_CALL")) {
        m_nestedProbe = QJsonObject();
        (void)automationCall(QStringLiteral("app_state"), QJsonObject());
    }
    if (name == "ui_list") return m_automationUi->list(args.value("includeHidden").toBool(true));
    if (name == "ui_get") return m_automationUi->get(args.value("id").toString());
    if (name == "ui_act") {
        // 折叠分组内的控件：先直接执行；只有因「控件隐藏」或「控件被禁用」失败且动作名合法时，
        // 才按自动化 ID 找到控件并展开其所在分组后重试。折叠分组会把内部控件禁用
        // （如 group_speck 内的 speckMinArea），展开后才会启用，所以这两种错误都要触发重试。
        // 只有确实展开了分组（返回值 true）才重试：已展开组里真正被禁用的控件不会被误展开任何东西。
        // 旧实现在权限校验前就按 objectName 展开分组：非法/被禁用控件的调用也会把分组打开，
        // 且自动生成的 "foo_1" 类 ID 无法反查到控件（AUD-10）。
        const QString controlId = args.value("id").toString();
        if (controlId.isEmpty()) return m_automationUi->act(args);
        const QJsonObject first = m_automationUi->act(args);
        if (first.value("ok").toBool()) return first;
        const QString err = first.value("error").toString();
        static const QStringList kActions{
            QStringLiteral("click"), QStringLiteral("set"), QStringLiteral("select"),
            QStringLiteral("expand"), QStringLiteral("collapse"), QStringLiteral("open"),
            QStringLiteral("close")};
        const bool collapsedRelated = (err == QStringLiteral("Control is hidden")
                                       || err == QStringLiteral("Control is disabled"));
        if (collapsedRelated && kActions.contains(args.value("action").toString())) {
            if (QWidget* control = m_automationUi->widgetForId(controlId)) {
                if (expandCollapsibleGroupFor(control))
                    return m_automationUi->act(args);
            }
        }
        return first;
    }
    if (name == "app_state") {
        const bool enig = currentSurfaceFinishKey().contains(QStringLiteral("沉金"));
        const Regions::Edge globalEdge = globalEdgeSettings();
        const bool edgeEnabled = globalEdge.enabled;
        const bool strokeMode = globalEdge.mode == 0;
        const bool metal = globalEdge.useMetal;
        const auto globals = globalRegionParameters();
        QJsonArray regionEdges;
        for (const Regions::Region& region : m_regions.items) {
            const Regions::Edge edge = region.edge.resolvedAgainst(globalEdge);
            const auto thresholds = Regions::effective(globals, region);
            regionEdges.append(QJsonObject{{"id",double(region.id)}, {"name",region.name},
                {"selected",m_regions.current() && m_regions.current()->id == region.id},
                // autoCreated 区分「自动分区」生成的区域与用户手绘区域：自动分区每次重建会整批替换前者。
                {"autoCreated",region.autoCreated},
                {"overrideGlobal",region.edge.overrideGlobal}, {"excludeStroke",region.edge.excludeStroke}, {"enabled",edge.enabled},
                {"mode",edge.mode == 0 ? "stroke" : "enhance"}, {"useMetal",edge.useMetal},
                {"width",edge.width}, {"exposeMetal",edge.exposeMetal}, {"smoothRadius",edge.smoothRadius},
                {"edgeMin",thresholds[Regions::EdgeMin]}, {"edgeMax",thresholds[Regions::EdgeMax]}});
        }
        return {{"ok",true},{"imageLoaded",!m_origin.isNull()},{"sourceSize",dimensions(m_origin.size())},
            // 自动分区是异步作业（AutoSegmentJob），不体现在 animationRunning 上；
            // 单独暴露运行标志，外部才能可靠判断「分区是否算完」而不用猜或盲轮询。
            {"autoSegmentRunning", !m_autoSegmentJob.isNull()},
            {"artMode", isDoubleSidedMode() ? QStringLiteral("double_sided") : QStringLiteral("backlit")},
            {"silkMode", isColorSilkMode() ? QStringLiteral("color") : QStringLiteral("normal")},
            {"previewMode", m_previewMode == PreviewMode::Mode3D ? QStringLiteral("3d") : QStringLiteral("2d")},
            {"previewSide", m_previewSide == BoardSide::Back ? QStringLiteral("back") : QStringLiteral("front")},
            {"boardShape", currentBoardShape().toJson()},
            {"camera3D", QJsonObject{{"yaw", m_pcb3dWidget ? double(m_pcb3dWidget->yaw()) : 0.0},
                                     {"pitch", m_pcb3dWidget ? double(m_pcb3dWidget->pitch()) : 0.0},
                                     {"distance", m_pcb3dWidget ? double(m_pcb3dWidget->distance()) : 0.0}}},
            {"lighting3D", [this]() {
                const auto ls = m_pcb3dWidget ? m_pcb3dWidget->lightingSettings() : Pcb3DPreviewWidget::LightingSettings{};
                return QJsonObject{
                    {"keyIntensityPct", ls.keyIntensityPct},
                    {"fillIntensityPct", ls.fillIntensityPct},
                    {"rimIntensityPct", ls.rimIntensityPct},
                    {"lightAzimuthDeg", ls.lightAzimuthDeg},
                    {"lightElevationDeg", ls.lightElevationDeg},
                    {"colorTempK", ls.colorTempK},
                    {"ambientIntensityPct", ls.ambientIntensityPct},
                    {"envIntensityPct", ls.envIntensityPct},
                    {"envRotationDeg", ls.envRotationDeg},
                    {"ambientTempK", ls.ambientTempK},
                    {"metalReflectPct", ls.metalReflectPct},
                    {"metalGlossPct", ls.metalGlossPct},
                    {"maskReflectPct", ls.maskReflectPct},
                    {"maskGlossPct", ls.maskGlossPct},
                    {"silkReflectPct", ls.silkReflectPct},
                    {"silkGlossPct", ls.silkGlossPct},
                    {"bareReflectPct", ls.bareReflectPct},
                    {"bareGlossPct", ls.bareGlossPct},
                    {"ledBacklightGainPct", ls.ledBacklightGainPct},
                    {"autoDimOnLed", ls.autoDimOnLed},
                    {"autoDimLevelPct", ls.autoDimLevelPct},
                    {"exposurePct", ls.exposurePct},
                    {"reliefStrengthPct", ls.reliefStrengthPct},
                    {"bgBrightnessPct", ls.bgBrightnessPct}
                };
            }()},
            {"projectArchiveError",property("projectArchiveError").toString()},
            {"edge", QJsonObject{{"enabled",edgeEnabled},{"strokeMode",strokeMode},{"useMetal",metal},
                {"strokeCornerEffective",edgeEnabled && strokeMode && metal},
                {"requirement",QStringLiteral("圆角/倒角仅在边缘操作开启、描边模式且使用金属时生效")}}},
            {"speck", QJsonObject{{"enabled",check_speckEnable && check_speckEnable->isChecked()},
                {"minArea",s_speckArea ? s_speckArea->value() : 0},
                {"edgeEnabled",check_edgeSpeckEnable && check_edgeSpeckEnable->isChecked()},
                {"edgeMinArea",s_edgeSpeckArea ? s_edgeSpeckArea->value() : 0}}},
            {"display", QJsonObject{{"antialias", m_previewSmooth}}},
            {"curveEdge", QJsonObject{{"radius", s_edgeSmooth->value()}, {"enabled",check_edgeSmooth->isChecked()},
                {"effectiveRadius",globalEdge.smoothRadius}}},
            {"regionEdges",regionEdges},
            {"globalMesh", QJsonObject{{"enabled", check_globalMesh && check_globalMesh->isChecked()},
                {"pitch", s_globalMeshPitch ? s_globalMeshPitch->value() : 8},
                {"shape", combo_globalMeshShape ? combo_globalMeshShape->currentIndex() : 0},
                {"arrangement", combo_globalMeshArrangement ? combo_globalMeshArrangement->currentIndex() : 0},
                {"grayMin", s_globalMeshGrayMin ? s_globalMeshGrayMin->value() : 0},
                {"grayMax", s_globalMeshGrayMax ? s_globalMeshGrayMax->value() : 100},
                {"jitter", s_globalMeshJitter ? s_globalMeshJitter->value() : 0},
                {"polarity", combo_globalMeshPolarity ? combo_globalMeshPolarity->currentIndex() : 0},
                {"variation", s_globalMeshVariation ? s_globalMeshVariation->value() : 0}}},
            {"mcp", QJsonObject{{"enabled",m_mcpEnabled},{"port",m_mcpPort},
                {"listening",m_mcpServer && m_mcpServer->isListening()},
                {"connections",m_mcpServer ? m_mcpServer->connectionCount() : 0},
                {"status",mcpStatusText()}}},
            {"controls",projectArgs()},{"animationRunning",m_automationUi->busy() || !m_collapseAnims.isEmpty() || !m_previewAnimations.isEmpty()},
            {"automation", QJsonObject{{"lastRejected", m_automationUi->lastRejected()},
                                       {"lastApplied", m_automationUi->lastApplied()},
                                       {"nestedProbe", m_nestedProbe}}},
            {"renderGeneration",double(m_progressiveRenderController.currentGeneration())},
            {"renderMs",double(m_lastRenderMs)},
            {"renderThreads",double(QThread::idealThreadCount())},
            {"render",QJsonObject{{"backend", QStringList{QStringLiteral("auto"), QStringLiteral("cpu"), QStringLiteral("gpu")}.value(m_renderBackendIndex, QStringLiteral("auto"))},
                                  {"active", ImageProcessor::activeRenderBackend()},
                                  {"device", ImageProcessor::gpuDeviceName()},
                                  {"error", GpuRenderBackend::lastError()}}},
            {"fullResolutionCurrent",m_fullResolutionGeneration == m_progressiveRenderController.currentGeneration()},
            {"leds", QJsonObject{
                {"enabled", !isDoubleSidedMode() && check_lightEnable && check_lightEnable->isChecked()},
                {"count", m_ledStrips.size()},
                {"back3DCount", m_pcb3dWidget ? m_pcb3dWidget->backLedStripCount() : 0}
            }},
            {"backlightAssembly", buildBacklightAssemblyStateJson()},
            {"tutorial", [this]() {
                QJsonArray checksArr;
                if (m_tutorial) {
                    for (const auto& c : m_tutorial->currentStepChecks()) {
                        checksArr.append(QJsonObject{{"label", c.label}, {"done", c.done}, {"optional", c.optional}});
                    }
                }
                return QJsonObject{
                    {"active", m_tutorial && m_tutorial->isActive()},
                    {"completed", TutorialGuideController::isFirstRunCompleted()},
                    {"track", m_tutorialTrack == TutorialTrack::ColorDoubleSided ? QStringLiteral("color_double_sided") : QStringLiteral("basic_backlit")},
                    {"cardScale", m_tutorial ? m_tutorial->cardScale() : 1.0},
                    {"stepIndex", m_tutorial ? m_tutorial->currentStepIndex() : 0},
                    {"stepCount", m_tutorial ? m_tutorial->stepCount() : 0},
                    {"stepId", m_tutorial ? m_tutorial->currentStepId() : QString()},
                    {"canAdvance", !m_tutorial || m_tutorial->canAdvanceCurrentStep()},
                    {"starterModeLocked", isTutorialBasicModeLocked()},
                    {"checks", checksArr}
                };
            }()},
            {"enig",QJsonObject{{"selected",enig},{"exposedPixels",double(m_enigPixels)}, {"totalPixels",double(m_enigTotalPixels)},
                {"percent",enig && m_enigTotalPixels ? QJsonValue(100.0*double(m_enigPixels)/double(m_enigTotalPixels)) : QJsonValue()},
                {"authoritative",enig && m_enigAuthoritative},{"denominator","imageArea"}}}};
    }
    if (name == "preview_state") return automationPreviewState(args.value("view").toString("composite"));
    if (name == "tutorial_control") {
        if (!m_tutorial) setupTutorial();
        const QString action = args.value("action").toString();
        if (action == QStringLiteral("start_basic")) {
            startTutorial(true, args.value("stepIndex").toInt(0), args.value("lockBasicMode").toBool(false));
        } else if (action == QStringLiteral("start_color_double")) {
            startColorDoubleSidedTutorial(args.value("stepIndex").toInt(0));
        } else if (action == QStringLiteral("set_scale")) {
            m_tutorial->setCardScale(args.value("scale").toDouble(1.0), args.value("persist").toBool(false));
        } else if (action == QStringLiteral("goto")) {
            m_tutorial->goToStep(args.value("stepIndex").toInt(0));
        } else if (action == QStringLiteral("resize_window")) {
            resize(args.value("width").toInt(width()), args.value("height").toInt(height()));
            QApplication::processEvents();
        } else {
            return failure("Unknown tutorial_control action");
        }
        return QJsonObject{
            {"ok", true},
            {"cardScale", m_tutorial->cardScale()},
            {"stepId", m_tutorial->currentStepId()},
            {"stepIndex", m_tutorial->currentStepIndex()},
            {"canAdvance", m_tutorial->canAdvanceCurrentStep()}
        };
    }
    if (name == "lighting3d_set") {
        if (!m_pcb3dWidget) return failure("3D preview unavailable");
        if (m_3dLightingDialog && m_3dLightingDialog->isVisible())
            return failure("Close the 3D lighting dialog before lighting3d_set");
        auto ls = args.value("reset").toBool(false) ? Pcb3DPreviewWidget::LightingSettings{} : m_pcb3dWidget->lightingSettings();
        auto setInt = [&](const char* key, int& field) {
            if (args.contains(QString::fromLatin1(key))) field = args.value(QString::fromLatin1(key)).toInt(field);
        };
        setInt("keyIntensityPct", ls.keyIntensityPct);
        setInt("fillIntensityPct", ls.fillIntensityPct);
        setInt("rimIntensityPct", ls.rimIntensityPct);
        setInt("lightAzimuthDeg", ls.lightAzimuthDeg);
        setInt("lightElevationDeg", ls.lightElevationDeg);
        setInt("colorTempK", ls.colorTempK);
        setInt("ambientIntensityPct", ls.ambientIntensityPct);
        setInt("envIntensityPct", ls.envIntensityPct);
        setInt("envRotationDeg", ls.envRotationDeg);
        setInt("ambientTempK", ls.ambientTempK);
        setInt("metalReflectPct", ls.metalReflectPct);
        setInt("metalGlossPct", ls.metalGlossPct);
        setInt("maskReflectPct", ls.maskReflectPct);
        setInt("maskGlossPct", ls.maskGlossPct);
        setInt("silkReflectPct", ls.silkReflectPct);
        setInt("silkGlossPct", ls.silkGlossPct);
        setInt("bareReflectPct", ls.bareReflectPct);
        setInt("bareGlossPct", ls.bareGlossPct);
        setInt("ledBacklightGainPct", ls.ledBacklightGainPct);
        setInt("autoDimLevelPct", ls.autoDimLevelPct);
        setInt("exposurePct", ls.exposurePct);
        setInt("reliefStrengthPct", ls.reliefStrengthPct);
        setInt("bgBrightnessPct", ls.bgBrightnessPct);
        if (args.contains("autoDimOnLed")) ls.autoDimOnLed = args.value("autoDimOnLed").toBool(ls.autoDimOnLed);
        m_pcb3dWidget->setLightingSettings(ls);
        if (args.value("persist").toBool(false)) {
            saveCurrent3DLightingSettings();
        }
        const auto cur = m_pcb3dWidget->lightingSettings();
        return QJsonObject{
            {"ok", true},
            {"lighting3D", QJsonObject{
                {"keyIntensityPct", cur.keyIntensityPct},
                {"fillIntensityPct", cur.fillIntensityPct},
                {"rimIntensityPct", cur.rimIntensityPct},
                {"lightAzimuthDeg", cur.lightAzimuthDeg},
                {"lightElevationDeg", cur.lightElevationDeg},
                {"colorTempK", cur.colorTempK},
                {"ambientIntensityPct", cur.ambientIntensityPct},
                {"envIntensityPct", cur.envIntensityPct},
                {"envRotationDeg", cur.envRotationDeg},
                {"ambientTempK", cur.ambientTempK},
                {"metalReflectPct", cur.metalReflectPct},
                {"metalGlossPct", cur.metalGlossPct},
                {"maskReflectPct", cur.maskReflectPct},
                {"maskGlossPct", cur.maskGlossPct},
                {"silkReflectPct", cur.silkReflectPct},
                {"silkGlossPct", cur.silkGlossPct},
                {"bareReflectPct", cur.bareReflectPct},
                {"bareGlossPct", cur.bareGlossPct},
                {"ledBacklightGainPct", cur.ledBacklightGainPct},
                {"autoDimOnLed", cur.autoDimOnLed},
                {"autoDimLevelPct", cur.autoDimLevelPct},
                {"exposurePct", cur.exposurePct},
                {"reliefStrengthPct", cur.reliefStrengthPct},
                {"bgBrightnessPct", cur.bgBrightnessPct}
            }}
        };
    }
    auto buildJlc3DStatusJson = [this]() -> QJsonObject {
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        const qint64 elapsedMs = (m_jlc3dTask.startedAtMs > 0)
            ? ((m_jlc3dTask.finishedAtMs > 0 ? m_jlc3dTask.finishedAtMs : nowMs) - m_jlc3dTask.startedAtMs)
            : 0;
        return QJsonObject{
            {"ok", true},
            {"state", m_jlc3dTask.state},
            {"busy", m_jlc3dTask.state == QStringLiteral("detecting") || m_jlc3dTask.state == QStringLiteral("running")},
            {"percent", m_jlc3dTask.percent},
            {"stage", m_jlc3dTask.stage},
            {"error", m_jlc3dTask.error},
            {"eprj3FilePath", m_jlc3dTask.eprj3FilePath},
            {"lastExportedEprj3Path", m_lastExportedEprj3Path},
            {"cliFound", m_jlc3dTask.cliFound},
            {"cliMode", m_jlc3dTask.cliMode},
            {"isColorSilk", m_jlc3dTask.isColorSilk},
            {"silkSyncedIn3D", m_jlc3dTask.silkSyncedIn3D},
            {"elapsedMs", double(qMax<qint64>(0, elapsedMs))}
        };
    };
    if (name == "jlc_3d_status") {
        return buildJlc3DStatusJson();
    }
    if (name == "backlight_config") {
        BacklightAssemblyConfig cfg = currentBacklightAssembly();
        if (args.contains("enabled")) cfg.enabled = args.value("enabled").toBool();
        if (args.contains("showDriverBoardIn3D")) cfg.showDriverBoardIn3D = args.value("showDriverBoardIn3D").toBool();
        if (args.contains("linkRadiusToStandoff")) cfg.linkRadiusToStandoff = args.value("linkRadiusToStandoff").toBool();
        if (args.contains("standoffSpec")) cfg.standoffSpec = qBound(0, args.value("standoffSpec").toInt(), 1);
        if (args.contains("standoffCount")) cfg.standoffCount = (args.value("standoffCount").toInt() == 2) ? 2 : 4;
        if (args.contains("standoffHeightMm")) cfg.standoffHeightMm = qBound(2.0, args.value("standoffHeightMm").toDouble(), 10.0);
        if (args.contains("driverMaskColor")) cfg.driverMaskColor = qBound(0, args.value("driverMaskColor").toInt(), 6);
        if (args.contains("lightSourceMode")) cfg.lightSourceMode = qBound(0, args.value("lightSourceMode").toInt(), 2);
        if (args.contains("smdPackage")) cfg.smdPackage = qBound(0, args.value("smdPackage").toInt(), 2);
        if (args.contains("allowFil26mm")) cfg.allowFil26mm = args.value("allowFil26mm").toBool();
        if (args.contains("allowFil38mm")) cfg.allowFil38mm = args.value("allowFil38mm").toBool();
        if (args.contains("allowFil53mm")) cfg.allowFil53mm = args.value("allowFil53mm").toBool();
        if (args.contains("fixedCatalogColor")) cfg.fixedCatalogColor = qBound(-1, args.value("fixedCatalogColor").toInt(), BacklightAssemblyConfig::CatalogColorCount - 1);
        if (args.contains("powerMode")) cfg.powerMode = qBound(0, args.value("powerMode").toInt(), 1);
        if (args.contains("chargerIc")) cfg.chargerIc = qBound(0, args.value("chargerIc").toInt(), 2);
        if (args.contains("batteryConnector")) cfg.batteryConnector = qBound(0, args.value("batteryConnector").toInt(), 2);
        if (args.contains("includeBatteryProtection")) cfg.includeBatteryProtection = args.value("includeBatteryProtection").toBool();
        if (args.contains("controlMode")) cfg.controlMode = qBound(0, args.value("controlMode").toInt(), 4);
        if (args.contains("dimmerIc")) cfg.dimmerIc = qBound(0, args.value("dimmerIc").toInt(), 2);
        if (args.contains("passivePackage")) cfg.passivePackage = qBound(0, args.value("passivePackage").toInt(), 2);
        if (args.contains("usbEdge")) cfg.usbEdge = qBound(0, args.value("usbEdge").toInt(), 3);
        if (args.contains("usbPosPct")) cfg.usbPosPct = qBound(15, args.value("usbPosPct").toInt(), 85);
        if (args.contains("controlEdge")) cfg.controlEdge = qBound(0, args.value("controlEdge").toInt(), 3);
        if (args.contains("controlPosPct")) cfg.controlPosPct = qBound(15, args.value("controlPosPct").toInt(), 85);
        if (args.contains("panelizeMode")) cfg.panelizeMode = qBound(0, args.value("panelizeMode").toInt(), 2);

        applyBacklightAssemblyToUI(cfg);
        if (args.contains("ledCount")) {
            const int cnt = args.value("ledCount").toInt();
            if (s_autoSense) {
                QSignalBlocker b(s_autoSense);
                s_autoSense->setValue(qBound(s_autoSense->minimum(), cnt, s_autoSense->maximum()));
                updateSliderLabelText(s_autoSense);
            }
            if (s_blLedCount) {
                QSignalBlocker b(s_blLedCount);
                s_blLedCount->setValue(qBound(s_blLedCount->minimum(), cnt, s_blLedCount->maximum()));
                updateSliderLabelText(s_blLedCount);
            }
        }
        if (args.value("autoLayout").toBool(false) && !m_origin.isNull()) {
            autoSuggestLEDs();
        } else {
            if (cfg.enabled && cfg.linkRadiusToStandoff && s_ledRad && !m_origin.isNull()) {
                const int physRad = BacklightAssembly::computePhysicalLightRadiusPx(cfg, currentBoardShape(), m_origin.size());
                QSignalBlocker b(s_ledRad);
                s_ledRad->setValue(qBound(s_ledRad->minimum(), physRad, s_ledRad->maximum()));
                updateSliderLabelText(s_ledRad);
                for (LEDStrip& strip : m_ledStrips) strip.radius = s_ledRad->value();
            }
            refreshBacklightElectricalSummary();
            if (!m_origin.isNull()) updateProcess();
        }
        QJsonObject out = buildBacklightAssemblyStateJson();
        out.insert(QStringLiteral("ok"), true);
        return out;
    }
    if (name == "backlight_simulate") {
        if (m_origin.isNull()) return failure("Load an image first");
        const BacklightAssemblyConfig cfg = currentBacklightAssembly();
        const BoardShapeConfig shape = currentBoardShape();
        const QSize artSz = !m_sides[0].origin.isNull() ? m_sides[0].origin.size() : m_origin.size();
        const QImage bottomMask = !m_sides[0].rawBottom.isNull()
            ? m_sides[0].rawBottom
            : m_layers.value(QStringLiteral("Bottom_Mask"));
        const QImage copperMask = !m_sides[0].rawCopper.isNull()
            ? m_sides[0].rawCopper
            : m_layers.value(QStringLiteral("Top_Copper"));

        const double pwmDuty = qBound(5.0, args.value("pwmDutyPct").toDouble(100.0), 100.0);
        const int batMah = qBound(100, args.value("batteryCapacityMah").toInt(1000), 10000);
        const bool incChg = args.value("includeChargingHeat").toBool(cfg.powerMode == BacklightAssemblyConfig::BatteryLiPo);

        BacklightCircuit::CircuitDesign design = BacklightCircuit::generateDesign(cfg, shape, artSz, m_ledStrips);
        int edaSyncedCount = 0;
        if (args.value("useEdaLayout").toBool(true) && !m_blEdaTask.livePcbComponents.isEmpty()) {
            QMap<QString, QJsonObject> byRef;
            for (const QJsonValue& v : m_blEdaTask.livePcbComponents) {
                const QJsonObject o = v.toObject();
                const QString ref = o.value(QStringLiteral("refDes")).toString().trimmed();
                if (!ref.isEmpty()) byRef.insert(ref, o);
            }
            for (auto& c : design.components) {
                auto it = byRef.constFind(c.refDes);
                if (it == byRef.constEnd()) continue;
                const QJsonObject& o = it.value();
                if (o.contains(QStringLiteral("xMm"))) c.xMm = o.value(QStringLiteral("xMm")).toDouble(c.xMm);
                if (o.contains(QStringLiteral("yMm"))) c.yMm = o.value(QStringLiteral("yMm")).toDouble(c.yMm);
                if (o.contains(QStringLiteral("side"))) c.side = o.value(QStringLiteral("side")).toString(c.side);
                if (o.contains(QStringLiteral("rotationDeg"))) c.rotationDeg = o.value(QStringLiteral("rotationDeg")).toDouble(c.rotationDeg);
                ++edaSyncedCount;
            }
        }
        const BacklightCircuit::SimulationResult sim = BacklightCircuit::runSimulation(
            design, bottomMask, copperMask, shape, m_ledStrips, pwmDuty, batMah, incChg);

        QString savedHeatmap;
        const QString heatmapPath = args.value("heatmapPath").toString().trimmed();
        if (!heatmapPath.isEmpty() && sim.optical.valid && !sim.optical.heatmapImage.isNull()) {
            const QFileInfo hfi(heatmapPath);
            if (!hfi.dir().exists()) QDir().mkpath(hfi.dir().absolutePath());
            if (!sim.optical.heatmapImage.save(heatmapPath, "PNG")) {
                return failure(QStringLiteral("Cannot save optical heatmap to %1").arg(heatmapPath));
            }
            savedHeatmap = hfi.absoluteFilePath();
        }
        QString savedThermal;
        const QString thermalPath = args.value("thermalPath").toString().trimmed();
        if (!thermalPath.isEmpty() && sim.thermal.valid && !sim.thermal.thermalMapImage.isNull()) {
            const QFileInfo tfi(thermalPath);
            if (!tfi.dir().exists()) QDir().mkpath(tfi.dir().absolutePath());
            if (!sim.thermal.thermalMapImage.save(thermalPath, "PNG")) {
                return failure(QStringLiteral("Cannot save 2D PCB thermal map to %1").arg(thermalPath));
            }
            savedThermal = tfi.absoluteFilePath();
        }

        int smtCount = 0;
        for (const auto& c : design.components) {
            if (c.smtAssemble) ++smtCount;
        }
        QJsonObject out;
        out.insert(QStringLiteral("ok"), true);
        out.insert(QStringLiteral("syncedFromEda"), edaSyncedCount > 0);
        out.insert(QStringLiteral("edaSyncedComponentCount"), edaSyncedCount);
        if (edaSyncedCount > 0 && !m_blEdaTask.projectName.isEmpty()) {
            out.insert(QStringLiteral("edaProjectName"), m_blEdaTask.projectName);
        }
        out.insert(QStringLiteral("boardPhysicalMm"), QJsonObject{
            {"width", design.boardPhysicalMm.width()},
            {"height", design.boardPhysicalMm.height()}
        });
        out.insert(QStringLiteral("componentCount"), design.components.size());
        out.insert(QStringLiteral("smtComponentCount"), smtCount);
        out.insert(QStringLiteral("netCount"), design.nets.size());
        out.insert(QStringLiteral("simulation"), sim.toJson());
        if (!savedHeatmap.isEmpty()) out.insert(QStringLiteral("heatmapPath"), savedHeatmap);
        if (!savedThermal.isEmpty()) out.insert(QStringLiteral("thermalPath"), savedThermal);
        if (args.value("includeDesign").toBool(false)) out.insert(QStringLiteral("design"), design.toJson());
        return out;
    }
    if (name == "backlight_export_stage2") {
        if (m_origin.isNull()) return failure("Load an image first");
        const QString directory = args.value("directory").toString().trimmed();
        if (directory.isEmpty()) return failure("Output directory is required");
        const QString projectName = args.value("projectName").toString(QStringLiteral("Backlight_Driver")).trimmed();
        const double pwmDuty = qBound(5.0, args.value("pwmDutyPct").toDouble(100.0), 100.0);
        const int batMah = qBound(100, args.value("batteryCapacityMah").toInt(1000), 10000);

        const BacklightAssemblyConfig cfg = currentBacklightAssembly();
        const bool incChg = args.value("includeChargingHeat").toBool(cfg.powerMode == BacklightAssemblyConfig::BatteryLiPo);
        const BoardShapeConfig shape = currentBoardShape();
        const QSize artSz = !m_sides[0].origin.isNull() ? m_sides[0].origin.size() : m_origin.size();
        const QImage bottomMask = !m_sides[0].rawBottom.isNull()
            ? m_sides[0].rawBottom
            : m_layers.value(QStringLiteral("Bottom_Mask"));
        const QImage copperMask = !m_sides[0].rawCopper.isNull()
            ? m_sides[0].rawCopper
            : m_layers.value(QStringLiteral("Top_Copper"));

        BacklightCircuit::CircuitDesign design = BacklightCircuit::generateDesign(cfg, shape, artSz, m_ledStrips);
        if (!m_blEdaTask.livePcbComponents.isEmpty()) {
            QMap<QString, QJsonObject> byRef;
            for (const QJsonValue& v : m_blEdaTask.livePcbComponents) {
                const QJsonObject o = v.toObject();
                const QString ref = o.value(QStringLiteral("refDes")).toString().trimmed();
                if (!ref.isEmpty()) byRef.insert(ref, o);
            }
            for (auto& c : design.components) {
                auto it = byRef.constFind(c.refDes);
                if (it == byRef.constEnd()) continue;
                const QJsonObject& o = it.value();
                if (o.contains(QStringLiteral("xMm"))) c.xMm = o.value(QStringLiteral("xMm")).toDouble(c.xMm);
                if (o.contains(QStringLiteral("yMm"))) c.yMm = o.value(QStringLiteral("yMm")).toDouble(c.yMm);
                if (o.contains(QStringLiteral("side"))) c.side = o.value(QStringLiteral("side")).toString(c.side);
                if (o.contains(QStringLiteral("rotationDeg"))) c.rotationDeg = o.value(QStringLiteral("rotationDeg")).toDouble(c.rotationDeg);
            }
        }
        const BacklightCircuit::SimulationResult sim = BacklightCircuit::runSimulation(
            design, bottomMask, copperMask, shape, m_ledStrips, pwmDuty, batMah, incChg);
        const BacklightCircuit::Stage2ExportResult res = BacklightCircuit::exportStage2Package(
            design, sim, directory, projectName);
        if (!res.ok) return failure(res.error.isEmpty() ? QStringLiteral("Stage 2 export failed") : res.error);
        QJsonObject out = res.toJson();
        out.insert(QStringLiteral("simulation"), sim.toJson());
        return out;
    }
    auto buildBacklightEdaStatusJson = [this]() -> QJsonObject {
        QJsonArray missArr;
        for (const QString& m : m_blEdaTask.missingDevices) missArr.append(m);
        qint64 elapsed = 0;
        if (m_blEdaTask.startedAtMs > 0) {
            const qint64 endMs = (m_blEdaTask.finishedAtMs > 0) ? m_blEdaTask.finishedAtMs : QDateTime::currentMSecsSinceEpoch();
            elapsed = qMax<qint64>(0, endMs - m_blEdaTask.startedAtMs);
        }
        return QJsonObject{
            {"ok", true},
            {"state", m_blEdaTask.state},
            {"percent", m_blEdaTask.percent},
            {"stage", m_blEdaTask.stage},
            {"error", m_blEdaTask.error},
            {"projectUuid", m_blEdaTask.projectUuid},
            {"projectName", m_blEdaTask.projectName},
            {"boardName", m_blEdaTask.boardName},
            {"schPlacedCount", m_blEdaTask.schPlacedCount},
            {"pcbMovedCount", m_blEdaTask.pcbMovedCount},
            {"livePcbComponentCount", m_blEdaTask.livePcbComponents.size()},
            {"hasOpenSession", !m_blEdaTask.sessionId.isEmpty()},
            {"importedToPcb", m_blEdaTask.importedToPcb},
            {"outlineCreated", m_blEdaTask.outlineCreated},
            {"standoffHolesCreated", m_blEdaTask.standoffHolesCreated},
            {"missingDevices", missArr},
            {"elapsedMs", elapsed}
        };
    };
    if (name == "backlight_eda_status") {
        return buildBacklightEdaStatusJson();
    }
    if (name == "backlight_sync_from_eda") {
        if (m_origin.isNull()) return failure("Load an image first");
        if (m_blEdaTask.state == QStringLiteral("detecting") || m_blEdaTask.state == QStringLiteral("running")) {
            QJsonObject st = buildBacklightEdaStatusJson();
            st.insert(QStringLiteral("started"), false);
            st.insert(QStringLiteral("alreadyRunning"), true);
            return st;
        }
        const BacklightAssemblyConfig cfg = currentBacklightAssembly();
        const BoardShapeConfig shape = currentBoardShape();
        const QSize artSz = !m_sides[0].origin.isNull() ? m_sides[0].origin.size() : m_origin.size();
        const QSizeF physMm = BacklightAssembly::resolveBoardPhysicalMm(shape, artSz);
        const QString prevSid = m_blEdaTask.sessionId;
        const QString prevProj = m_blEdaTask.projectName;
        const QString prevExe = m_blEdaTask.exePath;

        m_blEdaTask.state = QStringLiteral("running");
        m_blEdaTask.percent = 25;
        m_blEdaTask.stage = QStringLiteral("正在从嘉立创 EDA 实时读取当前 PCB 器件坐标...");
        m_blEdaTask.error.clear();
        m_blEdaTask.startedAtMs = QDateTime::currentMSecsSinceEpoch();
        m_blEdaTask.finishedAtMs = 0;

        auto launchSync = [this, prevSid, prevProj, physMm](const QString& exePath) {
            m_blEdaTask.exePath = exePath;
            JlcEdaCli::readLivePcbLayoutAsync(
                exePath, prevSid, prevProj, physMm.height(), this,
                [this](const JlcEdaCli::DriverEdaResult& res) {
                    m_blEdaTask.finishedAtMs = QDateTime::currentMSecsSinceEpoch();
                    if (res.ok && !res.livePcbComponents.isEmpty()) {
                        m_blEdaTask.sessionId = res.sessionId;
                        if (!res.projectUuid.isEmpty()) m_blEdaTask.projectUuid = res.projectUuid;
                        if (!res.projectName.isEmpty()) m_blEdaTask.projectName = res.projectName;
                        m_blEdaTask.livePcbComponents = res.livePcbComponents;
                        m_blEdaTask.pcbMovedCount = res.livePcbComponents.size();
                        m_blEdaTask.state = QStringLiteral("done");
                        m_blEdaTask.percent = 100;
                        m_blEdaTask.stage = QStringLiteral("已同步嘉立创 EDA 最新 PCB 布局（共 %1 个器件），可调用 backlight_simulate 运行真实 2D 热仿真")
                            .arg(res.livePcbComponents.size());
                        m_blEdaTask.error.clear();
                    } else {
                        m_blEdaTask.state = QStringLiteral("error");
                        m_blEdaTask.error = res.error.isEmpty()
                            ? QStringLiteral("未能从嘉立创 EDA 读取到 PCB 器件坐标")
                            : res.error;
                    }
                });
        };

        if (!prevExe.isEmpty()) {
            launchSync(prevExe);
        } else {
            JlcEdaCli::detectModeAsync(this, [this, launchSync](const JlcEdaCli::ModeInfo& info) {
                if (!info.cliFound || info.exePath.isEmpty()) {
                    m_blEdaTask.state = QStringLiteral("error");
                    m_blEdaTask.percent = 0;
                    m_blEdaTask.error = QStringLiteral("未检测到嘉立创 EDA 专业版 CLI");
                    m_blEdaTask.finishedAtMs = QDateTime::currentMSecsSinceEpoch();
                    return;
                }
                launchSync(info.exePath);
            });
        }
        QJsonObject st = buildBacklightEdaStatusJson();
        st.insert(QStringLiteral("started"), true);
        st.insert(QStringLiteral("alreadyRunning"), false);
        return st;
    }
    if (name == "backlight_open_in_eda") {
        if (m_origin.isNull()) return failure("Load an image first");
        if (m_blEdaTask.state == QStringLiteral("detecting") || m_blEdaTask.state == QStringLiteral("running")) {
            QJsonObject st = buildBacklightEdaStatusJson();
            st.insert(QStringLiteral("started"), false);
            st.insert(QStringLiteral("alreadyRunning"), true);
            return st;
        }
        if (!m_blEdaTask.sessionId.isEmpty() && !m_blEdaTask.exePath.isEmpty()) {
            JlcEdaCli::releaseSessionAsync(m_blEdaTask.exePath, m_blEdaTask.sessionId, false);
        }
        const BacklightAssemblyConfig cfg = currentBacklightAssembly();
        const BoardShapeConfig shape = currentBoardShape();
        const QSize artSz = !m_sides[0].origin.isNull() ? m_sides[0].origin.size() : m_origin.size();
        const QString projName = args.value("projectName").toString(QStringLiteral("PCB_Backlight_Driver")).trimmed();
        const bool keepOpen = args.value("keepWindowOpen").toBool(true);

        const BacklightCircuit::CircuitDesign design = BacklightCircuit::generateDesign(cfg, shape, artSz, m_ledStrips);
        QJsonObject payload = design.toJson();
        payload.insert(QStringLiteral("projectName"), projName);
        const int refPx = 400;
        const double aspect = design.boardPhysicalMm.width() / qMax(1.0, design.boardPhysicalMm.height());
        const QSize refSz(aspect >= 1.0 ? refPx : qMax(64, int(std::round(refPx * aspect))),
                          aspect >= 1.0 ? qMax(64, int(std::round(refPx / aspect))) : refPx);
        const QPolygonF poly = BoardShape::buildUnifiedOutlinePolygon(shape, refSz, false);
        QJsonArray olArr;
        for (const QPointF& pt : poly) {
            olArr.append(QJsonArray{
                std::round(pt.x() / double(qMax(1, refSz.width())) * design.boardPhysicalMm.width() * 100.0) / 100.0,
                std::round(pt.y() / double(qMax(1, refSz.height())) * design.boardPhysicalMm.height() * 100.0) / 100.0
            });
        }
        payload.insert(QStringLiteral("outlinePointsMm"), olArr);

        m_blEdaTask = BacklightEdaTaskState{};
        m_blEdaTask.state = QStringLiteral("detecting");
        m_blEdaTask.percent = 3;
        m_blEdaTask.stage = QStringLiteral("正在检测嘉立创 EDA 专业版 CLI 与运行模式...");
        m_blEdaTask.startedAtMs = QDateTime::currentMSecsSinceEpoch();

        JlcEdaCli::detectModeAsync(this, [this, payload, keepOpen](const JlcEdaCli::ModeInfo& info) {
            if (!info.cliFound || info.exePath.isEmpty()) {
                m_blEdaTask.state = QStringLiteral("error");
                m_blEdaTask.percent = 0;
                m_blEdaTask.error = QStringLiteral("未检测到嘉立创 EDA 专业版 CLI");
                m_blEdaTask.finishedAtMs = QDateTime::currentMSecsSinceEpoch();
                return;
            }
            if (!info.isHalfOfflineOrOffline()) {
                m_blEdaTask.state = QStringLiteral("error");
                m_blEdaTask.percent = 0;
                m_blEdaTask.error = QStringLiteral("嘉立创 EDA 未处于半离线或离线模式（当前：%1）").arg(info.mode);
                m_blEdaTask.finishedAtMs = QDateTime::currentMSecsSinceEpoch();
                return;
            }
            m_blEdaTask.exePath = info.exePath;
            m_blEdaTask.state = QStringLiteral("running");
            m_blEdaTask.percent = 10;
            m_blEdaTask.stage = QStringLiteral("正在嘉立创 EDA 中创建工程、放入真实立创原理图符号与 PCB 封装...");

            JlcEdaCli::buildDriverCircuitInEdaAsync(
                info.exePath, payload, keepOpen, this,
                [this](int pct, const QString& msg) {
                    m_blEdaTask.percent = qBound(0, pct, 100);
                    m_blEdaTask.stage = msg;
                },
                [this](const JlcEdaCli::DriverEdaResult& res) {
                    m_blEdaTask.finishedAtMs = QDateTime::currentMSecsSinceEpoch();
                    m_blEdaTask.sessionId = res.sessionId;
                    m_blEdaTask.projectUuid = res.projectUuid;
                    m_blEdaTask.projectName = res.projectName;
                    m_blEdaTask.boardName = res.boardName;
                    m_blEdaTask.schPlacedCount = res.schPlacedCount;
                    m_blEdaTask.pcbMovedCount = res.pcbMovedCount;
                    m_blEdaTask.importedToPcb = res.importedToPcb;
                    m_blEdaTask.outlineCreated = res.outlineCreated;
                    m_blEdaTask.standoffHolesCreated = res.standoffHolesCreated;
                    m_blEdaTask.missingDevices = res.missingDevices;
                    m_blEdaTask.livePcbComponents = res.livePcbComponents;
                    if (res.ok) {
                        m_blEdaTask.state = QStringLiteral("done");
                        m_blEdaTask.percent = 100;
                        m_blEdaTask.stage = QStringLiteral("已在嘉立创 EDA 中生成并定位全部真实原理图与 PCB 器件，并同步坐标就绪");
                        m_blEdaTask.error.clear();
                    } else {
                        m_blEdaTask.state = QStringLiteral("error");
                        m_blEdaTask.error = res.error;
                    }
                });
        });

        QJsonObject st = buildBacklightEdaStatusJson();
        st.insert(QStringLiteral("started"), true);
        st.insert(QStringLiteral("alreadyRunning"), false);
        return st;
    }
    if (QApplication::activeModalWidget()) return failure("Close the active modal dialog before operating the project or preview");
    if (name == "project_open") {
        if (m_automationUi->busy()) return failure("Wait for slider animation to finish");
        const QString path = args.value("path").toString();
        if (path.isEmpty()) return failure("Input path is empty");
        {
            const QFileInfo fi(path);
            // 目录/设备等「存在但不是普通文件」不应被说成「不存在」——自动化调用方据此排查会走偏。
            if (!fi.exists()) return failure("Input file does not exist");
            if (!fi.isFile()) return failure("Input path is not a regular file");
        }
        if (path.endsWith(".pcblg", Qt::CaseInsensitive)) {
            const bool ok = importProjectFromBlg(path);
            return ok ? QJsonObject{{"ok",true},{"sourceSize",dimensions(m_origin.size())}} : failure("Unable to load project");
        }
        const QString silkArg = args.value("silkMode").toString();
        const QString artArg = args.value("artMode").toString();
        const QString backPath = args.value("backPath").toString();
        // schema 里 silkMode / artMode 是 enum：未知值不能再静默忽略（否则调用方以为生效了）。
        if (!silkArg.isEmpty() && silkArg != QStringLiteral("normal") && silkArg != QStringLiteral("color"))
            return failure("Unknown silkMode (expected normal or color)");
        if (!artArg.isEmpty() && artArg != QStringLiteral("backlit") && artArg != QStringLiteral("double_sided"))
            return failure("Unknown artMode (expected backlit or double_sided)");
        if (artArg == QStringLiteral("double_sided") || !backPath.isEmpty()) {
            // 先完成全部校验，再改动丝印/艺术画模式；失败时不留半改状态。
            if (backPath.isEmpty() || !QFileInfo(backPath).isFile()) return failure("Double-sided mode requires existing backPath");
            // loadDoubleSidedImages 会先切 m_artMode 并清空背面文档；失败时丝印与艺术画模式都必须回滚，
            // 否则会停在“双面模式 + 背面图为空”的半改状态。
            if (!QImageReader(backPath).canRead()) return failure("backPath is not a readable image");
            if (!QImageReader(path).canRead()) return failure("path is not a readable image");
            const SilkMode previousSilk = m_silkMode;
            const ArtMode previousArt = m_artMode;
            if (silkArg == QStringLiteral("color")) setSilkMode(SilkMode::Color);
            else if (silkArg == QStringLiteral("normal")) setSilkMode(SilkMode::Normal);
            const bool ok = loadDoubleSidedImages(path, backPath);
            if (!ok) {
                if (m_artMode != previousArt) setArtMode(previousArt, false);
                if (m_silkMode != previousSilk) setSilkMode(previousSilk);
            }
            return ok ? QJsonObject{{"ok",true},{"sourceSize",dimensions(m_origin.size())},{"artMode",QStringLiteral("double_sided")}} : failure("Unable to load double-sided images");
        }
        const SilkMode previousSilk = m_silkMode;
        const ArtMode previousArt = m_artMode;
        if (silkArg == QStringLiteral("color")) setSilkMode(SilkMode::Color);
        else if (silkArg == QStringLiteral("normal")) setSilkMode(SilkMode::Normal);
        if (artArg == QStringLiteral("backlit") && isDoubleSidedMode()) {
            setArtMode(ArtMode::Backlit, false);
        }
        const bool ok = loadImageFromPath(path, false);
        if (!ok) {
            if (m_silkMode != previousSilk) setSilkMode(previousSilk);
            if (m_artMode != previousArt) setArtMode(previousArt, false);
        }
        return ok ? QJsonObject{{"ok",true},{"sourceSize",dimensions(m_origin.size())}} : failure("Unable to load image/project");
    }
    if (name == "project_save") {
        const QString path = args.value("path").toString();
        if (m_origin.isNull() || path.isEmpty() || !path.endsWith(".pcblg",Qt::CaseInsensitive)) return failure("Loaded image and .pcblg path required");
        syncArgsToJson();
        return saveProjectToBlg(path) ? QJsonObject{{"ok",true},{"path",QFileInfo(path).absoluteFilePath()}} : failure("Save failed");
    }
    if (name == "layers_export") {
        const QString directory = args.value("directory").toString();
        if (m_origin.isNull() || directory.isEmpty() || m_automationUi->busy()) return failure("Image and output directory required; wait for animations");
        if (!QDir().mkpath(directory)) return failure("Cannot create output directory");
        return exportAllLayersToDirectory(directory)
            ? QJsonObject{{"ok",true},{"directory",QDir(directory).absolutePath()}} : failure("Export failed");
    }
    if (name == "eprj3_export") {
        const QString directory = args.value("directory").toString();
        if (m_origin.isNull() || directory.isEmpty() || m_automationUi->busy()) return failure("Image and output directory required; wait for animations");
        if (!QDir().mkpath(directory)) return failure("Cannot create output directory");

        const QSize refSize = !m_sides[0].origin.isNull() ? m_sides[0].origin.size() : m_origin.size();
        const double aspect = (refSize.height() > 0) ? (double(refSize.width()) / double(refSize.height())) : 1.0;
        double wMm = args.value("widthMm").toDouble(0.0);
        double hMm = args.value("heightMm").toDouble(0.0);
        if (wMm <= 0.0 && hMm <= 0.0) {
            if (aspect >= 1.0) { wMm = 100.0; hMm = 100.0 / aspect; }
            else               { hMm = 100.0; wMm = 100.0 * aspect; }
        } else if (wMm > 0.0 && hMm <= 0.0) {
            hMm = wMm / aspect;
        } else if (hMm > 0.0 && wMm <= 0.0) {
            wMm = hMm * aspect;
        }

        Eprj3ExportOptions opts;
        opts.parentDirectory = directory;
        opts.projectName = args.value("projectName").toString(QStringLiteral("PCB_Art"));
        opts.widthMm = wMm;
        opts.heightMm = hMm;
        opts.simplifyContours = args.value("simplifyContours").toBool(false);

        const Eprj3ExportResult res = exportEprj3ToDirectory(opts);
        if (!res.ok) return failure(res.errorMessage.isEmpty() ? QStringLiteral("eprj3 export failed") : res.errorMessage);
        m_lastExportedEprj3Path = res.eprj3FilePath;
        if (args.value("showResultDialog").toBool(false)) {
            showEprj3ExportResultDialog(res);
        }
        return QJsonObject{
            {"ok", true},
            {"projectDir", res.projectDir},
            {"eprj3FilePath", res.eprj3FilePath},
            {"epcb2FilePath", res.epcb2FilePath},
            {"widthMm", opts.widthMm},
            {"heightMm", opts.heightMm},
            {"vectorLayerCount", res.vectorLayerCount},
            {"colorImageCount", res.colorImageCount},
            {"totalSubpaths", res.totalSubpaths}
        };
    }
    if (name == "jlc_open_3d") {
        if (m_jlc3dTask.state == QStringLiteral("detecting") || m_jlc3dTask.state == QStringLiteral("running")) {
            QJsonObject st = buildJlc3DStatusJson();
            st.insert(QStringLiteral("started"), false);
            st.insert(QStringLiteral("alreadyRunning"), true);
            return st;
        }
        QString eprj3Path = args.value("eprj3FilePath").toString().trimmed();
        if (eprj3Path.isEmpty()) eprj3Path = m_lastExportedEprj3Path;
        if (eprj3Path.isEmpty() || !QFileInfo::exists(eprj3Path)) {
            return failure(QStringLiteral("未找到可用的 .eprj3 文件，请先调用 eprj3_export 或传入有效的 eprj3FilePath"));
        }

        const bool colorSilk = args.contains("isColorSilk")
            ? args.value("isColorSilk").toBool()
            : isColorSilkMode();
        const QString maskColorKey = currentMaskColorKey();
        const QString finishKey = currentSurfaceFinishKey();
        const QString prevSessionId = m_jlc3dTask.sessionId;

        m_jlc3dTask = Jlc3DTaskState{};
        m_jlc3dTask.state = QStringLiteral("detecting");
        m_jlc3dTask.percent = 3;
        m_jlc3dTask.stage = QStringLiteral("正在检测嘉立创 EDA 专业版 CLI 与运行模式...");
        m_jlc3dTask.eprj3FilePath = eprj3Path;
        m_jlc3dTask.isColorSilk = colorSilk;
        m_jlc3dTask.startedAtMs = QDateTime::currentMSecsSinceEpoch();

        JlcEdaCli::detectModeAsync(this, [this, eprj3Path, prevSessionId, colorSilk, maskColorKey, finishKey](const JlcEdaCli::ModeInfo& info) {
            m_jlc3dTask.cliFound = info.cliFound;
            m_jlc3dTask.cliMode = info.mode;
            m_jlc3dTask.exePath = info.exePath;
            if (!info.cliFound || info.exePath.isEmpty()) {
                m_jlc3dTask.state = QStringLiteral("error");
                m_jlc3dTask.percent = 0;
                m_jlc3dTask.stage = QStringLiteral("未检测到嘉立创 EDA 专业版 CLI");
                m_jlc3dTask.error = info.error.isEmpty()
                    ? QStringLiteral("未检测到嘉立创 EDA 专业版 CLI，请确认已安装嘉立创 EDA 专业版。")
                    : info.error;
                m_jlc3dTask.finishedAtMs = QDateTime::currentMSecsSinceEpoch();
                return;
            }
            if (!info.isHalfOfflineOrOffline()) {
                m_jlc3dTask.state = QStringLiteral("error");
                m_jlc3dTask.percent = 0;
                m_jlc3dTask.stage = QStringLiteral("嘉立创 EDA 未处于半离线或离线模式");
                m_jlc3dTask.error = QStringLiteral("当前嘉立创 EDA 模式为 %1，需要半离线（HALF_OFFLINE）或离线（OFFLINE）模式才能通过 CLI 自动打开 3D 预览。")
                    .arg(info.mode.isEmpty() ? QStringLiteral("未连接/在线") : info.mode);
                m_jlc3dTask.finishedAtMs = QDateTime::currentMSecsSinceEpoch();
                return;
            }

            m_jlc3dTask.state = QStringLiteral("running");
            m_jlc3dTask.percent = 8;
            m_jlc3dTask.stage = QStringLiteral("已连接嘉立创 EDA（%1），正在导入工程并打开 3D 预览...").arg(info.mode);

            JlcEdaCli::openIn3DPreviewAsync(
                info.exePath,
                eprj3Path,
                prevSessionId,
                colorSilk,
                maskColorKey,
                finishKey,
                this,
                [this](int pct, const QString& msg) {
                    m_jlc3dTask.percent = qBound(0, pct, 100);
                    m_jlc3dTask.stage = msg;
                },
                [this, exePath = info.exePath](const JlcEdaCli::ActionResult& ar) {
                    m_jlc3dTask.finishedAtMs = QDateTime::currentMSecsSinceEpoch();
                    m_jlc3dTask.silkSyncedIn3D = ar.silkSyncedIn3D;
                    if (!ar.sessionId.isEmpty()) {
                        m_jlc3dTask.sessionId = ar.sessionId;
                    }
                    if (ar.ok) {
                        m_jlc3dTask.state = QStringLiteral("done");
                        m_jlc3dTask.percent = 100;
                        m_jlc3dTask.stage = QStringLiteral("已在嘉立创 EDA 专业版中打开 3D 预览");
                        m_jlc3dTask.error.clear();
                        if (!ar.sessionId.isEmpty()) {
                            JlcEdaCli::releaseSessionAsync(exePath, ar.sessionId, false);
                            m_jlc3dTask.sessionId.clear();
                        }
                    } else {
                        m_jlc3dTask.state = QStringLiteral("error");
                        m_jlc3dTask.stage = QStringLiteral("打开嘉立创 3D 预览失败");
                        m_jlc3dTask.error = ar.error.isEmpty()
                            ? QStringLiteral("嘉立创 CLI 导入或进入 3D 预览失败")
                            : ar.error;
                    }
                });
        });

        QJsonObject st = buildJlc3DStatusJson();
        st.insert(QStringLiteral("started"), true);
        st.insert(QStringLiteral("alreadyRunning"), false);
        return st;
    }
    const QString view = args.value("view").toString("composite");
    if (name == "preview_screenshot" && view.compare(QStringLiteral("eprj3_dialog"), Qt::CaseInsensitive) == 0) {
        QDialog *edlg = findChild<QDialog*>(QStringLiteral("eprj3ResultDialog"));
        if (!edlg || !edlg->isVisible()) return failure("eprj3ResultDialog is not open");
        QApplication::processEvents();
        QImage capture = edlg->grab().toImage();
        const double width = args.value("maxWidth").toDouble(1600);
        if (!std::isfinite(width) || width < 1 || width > 8192 || std::floor(width) != width) return failure("maxWidth must be an integer in 1..8192");
        if (capture.width() > width) capture = capture.scaledToWidth(int(width), Qt::SmoothTransformation);
        QByteArray bytes; QBuffer buffer(&bytes); buffer.open(QIODevice::WriteOnly); capture.save(&buffer, "PNG");
        const QString path = args.value("path").toString();
        if (!path.isEmpty() && !capture.save(path, "PNG")) return failure("Cannot save screenshot");
        auto *btn3d = edlg->findChild<QPushButton*>(QStringLiteral("btnJlcOpen3D"));
        auto *btnOrd = edlg->findChild<QPushButton*>(QStringLiteral("btnJlcOrderPcb"));
        auto *btnDl = edlg->findChild<QPushButton*>(QStringLiteral("btnJlcDownload"));
        auto *btnLaunch = edlg->findChild<QPushButton*>(QStringLiteral("btnJlcLaunch"));
        return {{"content",QJsonArray{QJsonObject{{"type","image"},{"mimeType","image/png"},{"data",QString::fromLatin1(bytes.toBase64())}},
            QJsonObject{{"type","text"},{"text",QString::fromUtf8(QJsonDocument(QJsonObject{
                {"ok",true},{"size",dimensions(capture.size())},
                {"mainWindowVisible", isVisible() && !isMinimized()},
                {"dialogVisible", edlg->isVisible()},
                {"jlcMode", edlg->property("jlcMode").toString()},
                {"jlcCliFound", edlg->property("jlcCliFound").toBool()},
                {"btnJlcOpen3DVisible", btn3d && btn3d->isVisible()},
                {"btnJlcOrderPcbVisible", btnOrd && btnOrd->isVisible()},
                {"btnJlcDownloadVisible", btnDl && btnDl->isVisible()},
                {"btnJlcLaunchVisible", btnLaunch && btnLaunch->isVisible()},
                {"jlcOpBusy", edlg->property("jlcOpBusy").toBool()},
                {"jlcOp3dOk", edlg->property("jlcOp3dOk").isValid() ? QJsonValue(edlg->property("jlcOp3dOk").toBool()) : QJsonValue()},
                {"jlcOpOrderOk", edlg->property("jlcOpOrderOk").isValid() ? QJsonValue(edlg->property("jlcOpOrderOk").toBool()) : QJsonValue()},
                {"jlcOrderUrl", edlg->property("jlcOrderUrl").toString()},
                {"jlcSwitchedMode", edlg->property("jlcSwitchedMode").toBool()},
                {"jlcOpError", edlg->property("jlcOpError").toString()}
            }).toJson(QJsonDocument::Compact))}}}}};
    }
    if (name == "preview_screenshot" && view.compare(QStringLiteral("dialog3d"), Qt::CaseInsensitive) == 0) {
        if (!m_3dLightingDialog || !m_3dLightingDialog->isVisible()) return failure("3D lighting dialog is not open");
        if (args.contains("tabIndex")) {
            if (auto *tw = m_3dLightingDialog->findChild<QTabWidget*>(QStringLiteral("tab3DLighting"))) {
                tw->setCurrentIndex(args.value("tabIndex").toInt(0));
            }
        }
        QApplication::processEvents();
        QImage capture = m_3dLightingDialog->grab().toImage();
        const double width = args.value("maxWidth").toDouble(1600);
        if (!std::isfinite(width) || width < 1 || width > 8192 || std::floor(width) != width) return failure("maxWidth must be an integer in 1..8192");
        if (capture.width() > width) capture = capture.scaledToWidth(int(width), Qt::SmoothTransformation);
        QByteArray bytes; QBuffer buffer(&bytes); buffer.open(QIODevice::WriteOnly); capture.save(&buffer, "PNG");
        const QString path = args.value("path").toString();
        if (!path.isEmpty() && !capture.save(path, "PNG")) return failure("Cannot save screenshot");
        return {{"content",QJsonArray{QJsonObject{{"type","image"},{"mimeType","image/png"},{"data",QString::fromLatin1(bytes.toBase64())}},
            QJsonObject{{"type","text"},{"text",QString::fromUtf8(QJsonDocument(QJsonObject{{"ok",true},{"size",dimensions(capture.size())}}).toJson(QJsonDocument::Compact))}}}}};
    }
    if (name == "preview_screenshot" && view.compare(QStringLiteral("backlight_sim"), Qt::CaseInsensitive) == 0) {
        if (!m_backlightSimDialog || !m_backlightSimDialog->isVisible()) return failure("backlightSimDialog is not open");
        if (args.contains("tabIndex")) {
            if (auto *tw = m_backlightSimDialog->findChild<QTabWidget*>(QStringLiteral("tabBacklightSim"))) {
                tw->setCurrentIndex(qBound(0, args.value("tabIndex").toInt(0), tw->count() - 1));
            }
        }
        QApplication::processEvents();
        QImage capture = m_backlightSimDialog->grab().toImage();
        const double width = args.value("maxWidth").toDouble(1600);
        if (!std::isfinite(width) || width < 1 || width > 8192 || std::floor(width) != width) return failure("maxWidth must be an integer in 1..8192");
        if (capture.width() > width) capture = capture.scaledToWidth(int(width), Qt::SmoothTransformation);
        QByteArray bytes; QBuffer buffer(&bytes); buffer.open(QIODevice::WriteOnly); capture.save(&buffer, "PNG");
        const QString path = args.value("path").toString();
        if (!path.isEmpty() && !capture.save(path, "PNG")) return failure("Cannot save screenshot");
        return {{"content",QJsonArray{QJsonObject{{"type","image"},{"mimeType","image/png"},{"data",QString::fromLatin1(bytes.toBase64())}},
            QJsonObject{{"type","text"},{"text",QString::fromUtf8(QJsonDocument(QJsonObject{{"ok",true},{"size",dimensions(capture.size())}}).toJson(QJsonDocument::Compact))}}}}};
    }
    if (name == "preview_screenshot" && view.compare(QStringLiteral("window"), Qt::CaseInsensitive) == 0) {
        QApplication::processEvents();
        QImage capture = this->grab().toImage();
        const double width = args.value("maxWidth").toDouble(1600);
        if (!std::isfinite(width) || width < 1 || width > 8192 || std::floor(width) != width) return failure("maxWidth must be an integer in 1..8192");
        if (capture.width() > width) capture = capture.scaledToWidth(int(width), Qt::SmoothTransformation);
        QByteArray bytes; QBuffer buffer(&bytes); buffer.open(QIODevice::WriteOnly); capture.save(&buffer, "PNG");
        const QString path = args.value("path").toString();
        if (!path.isEmpty() && !capture.save(path, "PNG")) return failure("Cannot save screenshot");
        return {{"content",QJsonArray{QJsonObject{{"type","image"},{"mimeType","image/png"},{"data",QString::fromLatin1(bytes.toBase64())}},
            QJsonObject{{"type","text"},{"text",QString::fromUtf8(QJsonDocument(QJsonObject{{"ok",true},{"size",dimensions(capture.size())}}).toJson(QJsonDocument::Compact))}}}}};
    }
    if (name == "preview_screenshot"
        && (view.compare(QStringLiteral("3d"), Qt::CaseInsensitive) == 0
            || ((view.isEmpty() || view.compare(QStringLiteral("composite"), Qt::CaseInsensitive) == 0)
                && m_previewMode == PreviewMode::Mode3D))) {
        if (m_origin.isNull()) return failure("Load an image first");
        if (!m_pcb3dWidget) return failure("3D preview unavailable");
        if (m_previewMode != PreviewMode::Mode3D) setPreviewMode(PreviewMode::Mode3D);
        if (args.contains("yaw") || args.contains("pitch") || args.contains("distance")) {
            m_pcb3dWidget->setCameraAngles(
                float(args.value("yaw").toDouble(m_pcb3dWidget->yaw())),
                float(args.value("pitch").toDouble(m_pcb3dWidget->pitch())),
                float(args.value("distance").toDouble(m_pcb3dWidget->distance())));
        }
        sync3DPreview(false);
        QApplication::processEvents();
        QImage capture = m_pcb3dWidget->grabFramebuffer();
        const double width = args.value("maxWidth").toDouble(1600);
        if (!std::isfinite(width) || width < 1 || width > 8192 || std::floor(width) != width) return failure("maxWidth must be an integer in 1..8192");
        if (capture.width() > width) capture = capture.scaledToWidth(int(width), Qt::SmoothTransformation);
        QByteArray bytes; QBuffer buffer(&bytes); buffer.open(QIODevice::WriteOnly); capture.save(&buffer, "PNG");
        const QString path = args.value("path").toString();
        if (!path.isEmpty() && !capture.save(path, "PNG")) return failure("Cannot save screenshot");
        return {{"content",QJsonArray{QJsonObject{{"type","image"},{"mimeType","image/png"},{"data",QString::fromLatin1(bytes.toBase64())}},
            QJsonObject{{"type","text"},{"text",QString::fromUtf8(QJsonDocument(QJsonObject{{"ok",true},{"size",dimensions(capture.size())},{"preview",automationPreviewState("3d")}}).toJson(QJsonDocument::Compact))}}}}};
    }
    if (name == "preview_pointer" && view.compare(QStringLiteral("3d"), Qt::CaseInsensitive) == 0) {
        if (!m_pcb3dWidget || !m_pcb3dWidget->isVisible()) return failure("Switch to 3D preview first");
        const double x = args.value("x").toDouble(-1), y = args.value("y").toDouble(-1);
        if (!std::isfinite(x) || !std::isfinite(y) || !m_pcb3dWidget->rect().contains(QPoint(int(x), int(y)))) return failure("Pointer is outside 3D viewport");
        const QString phase = args.value("phase").toString(), buttonName = args.value("button").toString("left");
        // 与 2D 分支一致：未知 button 名要报错，不能静默当成 left。
        if (buttonName != "left" && buttonName != "middle" && buttonName != "right") return failure("Unknown button");
        const Qt::MouseButton button = buttonName == "middle" ? Qt::MiddleButton : buttonName == "right" ? Qt::RightButton : Qt::LeftButton;
        auto send3D = [&](QEvent::Type type, Qt::MouseButton changed, Qt::MouseButtons buttons) {
            QMouseEvent event(type, QPointF(x, y), QPointF(m_pcb3dWidget->mapToGlobal(QPoint(int(x), int(y)))), changed, buttons, Qt::NoModifier);
            QApplication::sendEvent(m_pcb3dWidget, &event);
        };
        if (phase == "press") send3D(QEvent::MouseButtonPress, button, button);
        else if (phase == "move") send3D(QEvent::MouseMove, Qt::NoButton, button);
        else if (phase == "release") send3D(QEvent::MouseButtonRelease, button, Qt::NoButton);
        else if (phase == "click") {
            // 与 2D 分支及 schema 的 phase 枚举对齐：3D 之前缺 click，按 schema 调用会失败。
            send3D(QEvent::MouseButtonPress, button, button);
            send3D(QEvent::MouseButtonRelease, button, Qt::NoButton);
        }
        else return failure("Unknown pointer phase");
        return {{"ok", true}};
    }
    QLabel* label = automationPreviewLabel(view);
    if (!label) return failure("Unknown preview");
    const QImage image = label == l_composite ? current2DDisplayComposite() : m_previewLayers.value(m_layerPreviewKeys.value(label));
    if (image.isNull()) return failure("Load an image first");
    if (name == "preview_screenshot") {
        if (!label->isVisible()) return failure("Expand the preview before taking a viewport screenshot");
        const double width = args.value("maxWidth").toDouble(1600);
        if (!std::isfinite(width) || width < 1 || width > 8192 || std::floor(width) != width) return failure("maxWidth must be an integer in 1..8192");
        QImage capture = label->grab().toImage();
        if (capture.width() > width) capture = capture.scaledToWidth(int(width),Qt::SmoothTransformation);
        QByteArray bytes; QBuffer buffer(&bytes); buffer.open(QIODevice::WriteOnly); capture.save(&buffer,"PNG");
        const QString path = args.value("path").toString();
        if (!path.isEmpty() && !capture.save(path,"PNG")) return failure("Cannot save screenshot");
        return {{"content",QJsonArray{QJsonObject{{"type","image"},{"mimeType","image/png"},{"data",QString::fromLatin1(bytes.toBase64())}},
            QJsonObject{{"type","text"},{"text",QString::fromUtf8(QJsonDocument(QJsonObject{{"ok",true},{"size",dimensions(capture.size())},{"preview",automationPreviewState(view)}}).toJson(QJsonDocument::Compact))}}}}};
    }
    if (name == "preview_zoom") {
        if (!label->isVisible()) return failure("Expand the preview first");
        const double target = args.value("zoom").toDouble(-1);
        const double duration = args.value("durationMs").toDouble(240);
        if (!std::isfinite(target) || target < 0.2 || target > 8 || !std::isfinite(duration) || duration < 0 || duration > 5000 || std::floor(duration)!=duration) return failure("zoom must be 0.2..8, durationMs integer 0..5000");
        if (args.contains("centerX") != args.contains("centerY") || args.contains("anchorX") != args.contains("anchorY")) return failure("Both coordinate components are required");
        double oldZoom = label == l_composite ? m_previewZoom : m_layerPreviewStates[label].zoom;
        QPointF oldPan = label == l_composite ? m_previewPan : m_layerPreviewStates[label].pan;
        const QRectF oldRect = previewRect(label,image.size(),oldZoom,oldPan);
        const QPointF anchor(args.value("anchorX").toDouble(label->width()/2.0), args.value("anchorY").toDouble(label->height()/2.0));
        QPointF normalized((anchor.x()-oldRect.x())/oldRect.width(),(anchor.y()-oldRect.y())/oldRect.height());
        if (args.contains("centerX")) normalized = QPointF(args.value("centerX").toDouble(-1)/m_origin.width(),args.value("centerY").toDouble(-1)/m_origin.height());
        if (!std::isfinite(anchor.x()) || !std::isfinite(anchor.y()) || !QRectF(label->rect()).contains(anchor) || !std::isfinite(normalized.x()) || !std::isfinite(normalized.y()) || normalized.x()<0 || normalized.x()>1 || normalized.y()<0 || normalized.y()>1) return failure("Center or anchor is outside the image/viewport");
        const QRectF targetRect = previewRect(label,image.size(),target,QPointF());
        const QPointF targetPan = anchor - QPointF(targetRect.x()+normalized.x()*targetRect.width(),targetRect.y()+normalized.y()*targetRect.height());
        if (auto previous = m_previewAnimations.value(label)) { previous->stop(); previous->deleteLater(); }
        auto animation = new QVariantAnimation(this); m_previewAnimations[label] = animation;
        animation->setStartValue(0.0); animation->setEndValue(1.0); animation->setDuration(int(duration)); animation->setEasingCurve(QEasingCurve::InOutCubic);
        connect(animation,&QVariantAnimation::valueChanged,this,[this,label,image,oldZoom,target,oldPan,targetPan](const QVariant& value) {
            const double t=value.toDouble();
            if (label==l_composite) { m_previewZoom=oldZoom+(target-oldZoom)*t; m_previewPan=oldPan+(targetPan-oldPan)*t; updateCompositePreview(current2DDisplayComposite()); }
            else { PreviewState& state=m_layerPreviewStates[label]; state.zoom=oldZoom+(target-oldZoom)*t; state.pan=oldPan+(targetPan-oldPan)*t; updateLayerPreview(label,m_previewLayers.value(m_layerPreviewKeys.value(label)),state); }
        });
        connect(animation,&QVariantAnimation::finished,this,[this,label,animation](){ if (m_previewAnimations.value(label)==animation) m_previewAnimations.remove(label); animation->deleteLater(); });
        animation->start();
        return {{"ok",true},{"accepted",true},{"targetZoom",target},{"durationMs",duration},{"note","Pan is clamped to image edges"}};
    }
    if (name == "preview_pointer") {
        if (!label->isVisible()) return failure("Expand the preview first");
        const double x=args.value("x").toDouble(-1), y=args.value("y").toDouble(-1);
        if (!std::isfinite(x) || !std::isfinite(y) || !label->rect().contains(QPoint(int(x),int(y)))) return failure("Pointer is outside viewport");
        const QString phase=args.value("phase").toString(), buttonName=args.value("button").toString("left");
        if (buttonName!="left" && buttonName!="middle" && buttonName!="right") return failure("Unknown button");
        const Qt::MouseButton button=buttonName=="middle" ? Qt::MiddleButton : buttonName=="right" ? Qt::RightButton : Qt::LeftButton;
        Qt::KeyboardModifiers modifiers=Qt::NoModifier;
        for (const auto& item:args.value("modifiers").toArray()) { if(item=="shift") modifiers|=Qt::ShiftModifier; else if(item=="ctrl") modifiers|=Qt::ControlModifier; else if(item=="alt") modifiers|=Qt::AltModifier; else return failure("Unknown modifier"); }
        auto send=[&](QEvent::Type type,Qt::MouseButton changed) {
            QMouseEvent event(type,QPointF(x,y),QPointF(label->mapToGlobal(QPoint(int(x),int(y)))),changed,m_remotePointerButtons.value(label),modifiers);
            QApplication::sendEvent(label,&event);
        };
        if (phase=="press" || phase=="click") { m_remotePointerButtons[label]|=button; send(QEvent::MouseButtonPress,button); }
        if (phase=="move") send(QEvent::MouseMove,Qt::NoButton);
        if (phase=="release" || phase=="click") { m_remotePointerButtons[label]&=~button; send(QEvent::MouseButtonRelease,button); }
        if (phase!="press" && phase!="move" && phase!="release" && phase!="click") return failure("Unknown pointer phase");
        return {{"ok",true}};
    }
    return failure("Unknown tool");
}

bool MainWindow::expandCollapsibleGroupFor(QWidget *control) {
    if (!control) return false;
    bool expandedAny = false;
    for (auto it = m_collapsibleGroups.constBegin(); it != m_collapsibleGroups.constEnd(); ++it) {
        QWidget *content = it.value();
        if (!content || !content->isAncestorOf(control)) continue;
        if (content->property("automationExpanded").toBool()) continue; // 已展开
        QCheckBox *toggle = m_groupToggleCheckbox.value(it.key(), nullptr);
        if (toggle) {
            if (!toggle->isChecked()) toggle->setChecked(true);
        } else {
            toggleContent(content, true);
        }
        if (content->property("automationExpanded").toBool()) expandedAny = true;
    }
    return expandedAny;
}
