#include "mainwindow.h"
#include "gpurenderbackend.h"
#include "automationui.h"
#include "mcpserver.h"
#include <QApplication>
#include <QBuffer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QVariantAnimation>
#include <QMouseEvent>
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
    combo_surfaceFinish->setObjectName(QStringLiteral("surfaceFinish"));
    combo_maskColor->setObjectName(QStringLiteral("maskColor"));
    l_composite->setObjectName(QStringLiteral("preview.composite"));
    s_gold->setObjectName(QStringLiteral("goldThreshold"));
    s_silk->setObjectName(QStringLiteral("silkThreshold"));
    s_trans->setObjectName(QStringLiteral("transThreshold"));
    s_speckArea->setObjectName(QStringLiteral("speckMinArea"));
    check_speckEnable->setObjectName(QStringLiteral("speckEnable"));
    check_expandPreviews->setObjectName(QStringLiteral("expandPreviews"));
    if (s_edgeSmooth) s_edgeSmooth->setObjectName(QStringLiteral("edgeSmoothRadius"));
    if (radio_edgeStroke) radio_edgeStroke->setObjectName(QStringLiteral("edgeStroke"));
    if (radio_edgeEnhance) radio_edgeEnhance->setObjectName(QStringLiteral("edgeEnhance"));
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
    if (action_mcpSettings) action_mcpSettings->setObjectName(QStringLiteral("mcpSettingsOpen"));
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
    QLabel* label = automationPreviewLabel(view);
    if (!label) return failure(QStringLiteral("Unknown preview"));
    const QImage image = label == l_composite ? m_previewComposite : m_previewLayers.value(m_layerPreviewKeys.value(label));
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
    if (name == "ui_list") return m_automationUi->list(args.value("includeHidden").toBool(true));
    if (name == "ui_get") return m_automationUi->get(args.value("id").toString());
    if (name == "ui_act") {
        // 折叠分组内的控件：操作前先展开其所在分组（展开=启用，收起=关闭）。
        const QString controlId = args.value("id").toString();
        if (!controlId.isEmpty()) expandCollapsibleGroupFor(findChild<QWidget *>(controlId));
        return m_automationUi->act(args);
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
                {"overrideGlobal",region.edge.overrideGlobal}, {"excludeStroke",region.edge.excludeStroke}, {"enabled",edge.enabled},
                {"mode",edge.mode == 0 ? "stroke" : "enhance"}, {"useMetal",edge.useMetal},
                {"width",edge.width}, {"exposeMetal",edge.exposeMetal}, {"smoothRadius",edge.smoothRadius},
                {"edgeMin",thresholds[Regions::EdgeMin]}, {"edgeMax",thresholds[Regions::EdgeMax]}});
        }
        return {{"ok",true},{"imageLoaded",!m_origin.isNull()},{"sourceSize",dimensions(m_origin.size())},
            {"projectArchiveError",property("projectArchiveError").toString()},
            {"edge", QJsonObject{{"enabled",edgeEnabled},{"strokeMode",strokeMode},{"useMetal",metal},
                {"strokeCornerEffective",edgeEnabled && strokeMode && metal},
                {"requirement",QStringLiteral("圆角/倒角仅在边缘操作开启、描边模式且使用金属时生效")}}},
            {"speck", QJsonObject{{"enabled",check_speckEnable && check_speckEnable->isChecked()},
                {"minArea",s_speckArea ? s_speckArea->value() : 0}}},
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
            {"renderGeneration",double(m_progressiveRenderController.currentGeneration())},
            {"renderMs",double(m_lastRenderMs)},
            {"renderThreads",double(QThread::idealThreadCount())},
            {"render",QJsonObject{{"backend", QStringList{QStringLiteral("auto"), QStringLiteral("cpu"), QStringLiteral("gpu")}.value(m_renderBackendIndex, QStringLiteral("auto"))},
                                  {"active", ImageProcessor::activeRenderBackend()},
                                  {"device", ImageProcessor::gpuDeviceName()},
                                  {"error", GpuRenderBackend::lastError()}}},
            {"fullResolutionCurrent",m_fullResolutionGeneration == m_progressiveRenderController.currentGeneration()},
            {"enig",QJsonObject{{"selected",enig},{"exposedPixels",double(m_enigPixels)}, {"totalPixels",double(m_enigTotalPixels)},
                {"percent",enig && m_enigTotalPixels ? QJsonValue(100.0*double(m_enigPixels)/double(m_enigTotalPixels)) : QJsonValue()},
                {"authoritative",enig && m_enigAuthoritative},{"denominator","imageArea"}}}};
    }
    if (name == "preview_state") return automationPreviewState(args.value("view").toString("composite"));
    if (QApplication::activeModalWidget()) return failure("Close the active modal dialog before operating the project or preview");
    if (name == "project_open") {
        if (m_automationUi->busy()) return failure("Wait for slider animation to finish");
        const QString path = args.value("path").toString();
        if (path.isEmpty() || !QFileInfo(path).isFile()) return failure("Input file does not exist");
        const bool ok = path.endsWith(".pcblg", Qt::CaseInsensitive) ? importProjectFromBlg(path) : loadImageFromPath(path, false);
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
        if (m_fullResolutionGeneration != m_progressiveRenderController.currentGeneration()) updateProcess();
        const QString finish = currentSurfaceFinishKey();
        return m_layerGenerator.exportLayersToFiles(m_layers,directory,finish.contains(QStringLiteral("沉金")) ? "ENIG" : finish.contains("OSP") ? "OSP" : "HASL",m_ledStrips)
            ? QJsonObject{{"ok",true},{"directory",QDir(directory).absolutePath()}} : failure("Export failed");
    }
    const QString view = args.value("view").toString("composite");
    QLabel* label = automationPreviewLabel(view);
    if (!label) return failure("Unknown preview");
    const QImage image = label == l_composite ? m_previewComposite : m_previewLayers.value(m_layerPreviewKeys.value(label));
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
            if (label==l_composite) { m_previewZoom=oldZoom+(target-oldZoom)*t; m_previewPan=oldPan+(targetPan-oldPan)*t; updateCompositePreview(m_previewComposite); }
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

void MainWindow::expandCollapsibleGroupFor(QWidget *control) {
    if (!control) return;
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
    }
}
