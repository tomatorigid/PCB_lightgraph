#include "mainwindow.h"
#include "regionslider.h"
#include <QVBoxLayout>
#include <QGridLayout>
#include <QListWidget>
#include <QPushButton>
#include <QInputDialog>
#include <QLineEdit>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainterPathStroker>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QShortcut>
#include <QTimer>
#include <QApplication>
#include <QFontMetrics>
#include <QScrollArea>
#include <QStyle>
#include <QStyleHints>
#include <cmath>
#include <QJsonArray>
#include <limits>

using namespace Regions;

static QString regionValueText(int parameter, int value) {
    QString text = QStringLiteral("%1: %2").arg(title(parameter)).arg(value);
    if (parameter == Gold) {
        if (value < 0) text += AppLang::tr("（全部开窗铺铜）", " (Full Copper Open)");
        else if (value >= NoMetalThreshold) text += AppLang::tr("（无金属）", " (No Metal)");
    } else if (parameter == Silk || parameter == Copper) {
        if (value < 0) text += AppLang::tr("（全部触发）", " (All On)");
        else if (value >= maximum(parameter)) text += AppLang::tr("（全部不触发）", " (All Off)");
    }
    return text;
}

void MainWindow::updateControlWidth() {
    if (!m_controlScroll || !m_controlScroll->widget()) return;
    // 控制台不显示横向滚动条，字体缩放后必须给内容留足宽度。
    const int width = m_controlScroll->widget()->minimumSizeHint().width() + m_controlScroll->style()->pixelMetric(QStyle::PM_ScrollBarExtent) + 4;
    m_controlScroll->setMinimumWidth(width);
}

bool MainWindow::validateProjectArgs(const QJsonObject& root, const QSize& size, QVector<Region>& regions) const {
    if (root.contains("schemaVersion") && !root["schemaVersion"].isDouble()) return false;
    const double version = root.value("schemaVersion").toDouble(1);
    if ((version != 1 && version != 2) || !root.value("controls").isObject()) return false;
    const QJsonObject controls = root.value("controls").toObject();
    auto validInteger = [](const QJsonValue& value) {
        const double number = value.toDouble(std::numeric_limits<double>::quiet_NaN());
        return value.isDouble() && std::isfinite(number) && std::floor(number) == number && number >= -2147483648.0 && number <= 2147483647.0;
    };
    const QStringList numeric{"surfaceFinishIndex", "normalSurfaceFinishIndex", "maskColorIndex", "goldThresh", "silkThresh", "transThresh", "copperDepth", "autoSense",
        "ledRadius", "ledIntensity", "bareSubstrateGrayA", "bareSubstrateGrayB", "bareSubstrateColorSimilarity", "edgeThreshMin", "edgeThreshMax", "autoInvert"};
    for (const QString& name : numeric) if (controls.contains(name) && !validInteger(controls[name])) return false;
    const QStringList checks{"lightEnable", "showLEDOverlay", "bareSubstrateEnable", "bareSubstrateGrayMode", "edgeEnable", "useMetalEdge", "exposeMetalEdge"};
    for (const QString& name : checks) if (controls.contains(name) && !controls[name].isBool()) return false;
    if (controls.contains("edgeMode") && controls["edgeMode"].toString() != "stroke" && controls["edgeMode"].toString() != "enhance") return false;
    if (root.contains("experimental") && !root["experimental"].isObject()) return false;
    const QJsonObject experimental = root["experimental"].toObject();
    for (auto it = experimental.begin(); it != experimental.end(); ++it) {
        if (it.key() == "edgePrefilterEnabled" || it.key() == "dpEnabled") { if (!it.value().isBool()) return false; }
        else if (!it.value().isDouble() || !std::isfinite(it.value().toDouble()) || it.value().toDouble() < 0 || it.value().toDouble() > 1000) return false;
    }
    if (experimental.contains("edgePrefilterSigma") && experimental["edgePrefilterSigma"].toDouble() <= 0) return false;
    if (root.contains("ledStrips") && !root["ledStrips"].isArray()) return false;
    for (const QJsonValue& value : root["ledStrips"].toArray()) {
        if (!value.isObject()) return false;
        const QJsonObject strip = value.toObject();
        for (const QString& name : {QString("startX"), QString("startY"), QString("endX"), QString("endY"), QString("radius"), QString("r"), QString("g"), QString("b"), QString("a")})
            if (strip.contains(name) && !validInteger(strip[name])) return false;
    }
    if (root.contains("artMode") && root["artMode"].toString() != QStringLiteral("backlit")
        && root["artMode"].toString() != QStringLiteral("double_sided")) return false;
    if (root.contains("silkMode") && root["silkMode"].toString() != QStringLiteral("normal")
        && root["silkMode"].toString() != QStringLiteral("color")) return false;
    if (root.contains("backImageFileName") && !root["backImageFileName"].isString()) return false;
    if (root.contains("backSide") && !root["backSide"].isObject()) return false;
    if (root.contains("boardShape") && (!root["boardShape"].isObject() || !BoardShapeConfig::validateJson(root["boardShape"].toObject()))) return false;
    return Model::fromJson(root.value("regions"), size, regions);
}

Parameters MainWindow::globalRegionParameters() const {
    Parameters values;
    for (int p = 0; p < ParameterCount; ++p) if (m_globalRegionSliders[p]) values[p] = m_globalRegionSliders[p]->value();
    return values;
}

Edge MainWindow::globalEdgeSettings() const {
    Edge edge;
    const bool edgeGroupEnabled = check_edgeEnable && check_edgeEnable->isChecked();
    edge.enabled = edgeGroupEnabled;
    if (radio_edgeEnhance && radio_edgeEnhance->isChecked()) edge.mode = 1;
    if (check_useMetalEdge) edge.useMetal = check_useMetalEdge->isChecked();
    if (s_edgeWidth) edge.width = s_edgeWidth->value();
    if (check_exposeMetalEdge) edge.exposeMetal = check_exposeMetalEdge->isChecked();
    if (edgeGroupEnabled && check_edgeSmooth && check_edgeSmooth->isChecked() && s_edgeSmooth)
        edge.smoothRadius = s_edgeSmooth->value();
    return edge;
}

void MainWindow::setGlobalRegionParameters(const Parameters& values) {
    for (int p = 0; p < ParameterCount; ++p) {
        QSignalBlocker blocker(m_globalRegionSliders[p]);
        m_globalRegionSliders[p]->setValue(values[p]);
        if (QLabel* label = m_globalRegionSliders[p]->property("valueLabel").value<QLabel*>())
            label->setText(regionValueText(p, values[p]));
    }
    m_knownGlobals = values;
}
void MainWindow::setupRegionUI(QVBoxLayout* layout) {
    m_globalRegionSliders = {{s_gold, s_silk, s_trans, s_copperDepth, s_bareSubstrateGrayA, s_bareSubstrateGrayB,
        s_bareSubstrateColorSimilarity, s_edgeThresh, s_edgeThreshMax, s_speckArea}};
    for (int p = 0; p < ParameterCount; ++p) m_globalRegionSliders[p]->setObjectName("global_" + key(p));
    auto group = new QGroupBox(AppLang::tr("区域选择/编辑", "Region Selection / Edit"));
    m_regionGroup = group;
    group->setObjectName("groupRegions");
    auto outer = new QVBoxLayout(group);
    m_regionContent = new QWidget(group);
    auto inner = new QVBoxLayout(m_regionContent);
    inner->setContentsMargins(0, 0, 0, 0);
    m_regionEnabled = new QCheckBox(group); m_regionEnabled->hide();
    m_regionList = new QListWidget;
    m_regionList->setObjectName("regionList"); m_regionList->setMaximumHeight(110);
    m_regionList->setMinimumHeight(70); m_regionList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    inner->addWidget(m_regionList);
    connect(m_regionList, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item) {
        if (item) selectRegion(item->data(Qt::UserRole).toUInt());
    });
    const QStringList names{AppLang::tr("选择", "Select"), AppLang::tr("矩形", "Rectangle"), AppLang::tr("套索", "Lasso"), AppLang::tr("画笔", "Brush"), AppLang::tr("魔棒", "Magic Wand"), AppLang::tr("智能套索", "Smart Lasso")};
    m_regionToolCombo = new QComboBox;
    m_regionToolCombo->setObjectName("regionTool"); m_regionToolCombo->addItems(names);
    connect(m_regionToolCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        if (index >= 0) setRegionTool(Tool(index));
    });
    inner->addWidget(m_regionToolCombo);
    m_regionBrushControls = new QWidget;
    auto brushLayout = new QVBoxLayout(m_regionBrushControls); brushLayout->setContentsMargins(0, 0, 0, 0);
    m_brushSizeLabel = new QLabel;
    m_regionBrushSize = new QSlider(Qt::Horizontal); m_regionBrushSize->setRange(1, 160); m_regionBrushSize->setValue(24);
    m_regionBrushSize->setProperty("titleZh", QStringLiteral("画笔粗细"));
    m_regionBrushSize->setProperty("titleEn", QStringLiteral("Brush Size"));
    m_regionBrushSize->setProperty("valueLabel", QVariant::fromValue(m_brushSizeLabel));
    bindSliderLabelEdit(m_brushSizeLabel, m_regionBrushSize);
    auto updateBrush = [this]() { m_brushSizeLabel->setText(QStringLiteral("%1: %2").arg(sliderTitle(m_regionBrushSize)).arg(m_regionBrushSize->value())); };
    connect(m_regionBrushSize, &QSlider::valueChanged, this, updateBrush); updateBrush();
    brushLayout->addWidget(m_brushSizeLabel); brushLayout->addWidget(m_regionBrushSize); inner->addWidget(m_regionBrushControls);
    m_regionWandControls = new QWidget;
    auto wandLayout = new QVBoxLayout(m_regionWandControls); wandLayout->setContentsMargins(0, 0, 0, 0);
    m_wandToleranceLabel = new QLabel;
    m_wandTolerance = new QSlider(Qt::Horizontal); m_wandTolerance->setRange(0, 100); m_wandTolerance->setValue(15);
    m_wandTolerance->setProperty("titleZh", QStringLiteral("纳入阈值"));
    m_wandTolerance->setProperty("titleEn", QStringLiteral("Tolerance"));
    m_wandTolerance->setProperty("valueLabel", QVariant::fromValue(m_wandToleranceLabel));
    bindSliderLabelEdit(m_wandToleranceLabel, m_wandTolerance);
    m_wandTolerance->setToolTip(AppLang::tr("魔棒/智能套索的颜色纳入阈值：越大纳入的像素越多。", "Color tolerance for Magic Wand / Smart Lasso: larger values include more pixels."));
    auto updateTolerance = [this]() { cancelRegionGesture(); m_wandToleranceLabel->setText(QStringLiteral("%1: %2").arg(sliderTitle(m_wandTolerance)).arg(m_wandTolerance->value())); };
    connect(m_wandTolerance, &QSlider::valueChanged, this, updateTolerance); updateTolerance();
    m_wandGlobal = new QCheckBox(AppLang::tr("全图同色", "Global Color Match"));
    connect(m_wandGlobal, &QCheckBox::toggled, this, [this]() { cancelRegionGesture(); });
    wandLayout->addWidget(m_wandToleranceLabel); wandLayout->addWidget(m_wandTolerance); wandLayout->addWidget(m_wandGlobal);
    inner->addWidget(m_regionWandControls);
    m_autoLabel = new QLabel; m_autoLabel->setWordWrap(true);
    inner->addWidget(m_autoLabel);
    m_autoMinAreaLabel = new QLabel; m_autoMinAreaLabel->setWordWrap(true); m_autoMinArea = new QSlider(Qt::Horizontal); m_autoMinArea->setRange(0, 100); m_autoMinArea->setValue(2);
    m_autoMinArea->setProperty("titleZh", QStringLiteral("最小区域面积 (%)"));
    m_autoMinArea->setProperty("titleEn", QStringLiteral("Min Region Area (%)"));
    m_autoMinArea->setProperty("valueLabel", QVariant::fromValue(m_autoMinAreaLabel));
    bindSliderLabelEdit(m_autoMinAreaLabel, m_autoMinArea);
    m_autoHoleLabel = new QLabel; m_autoHoleLabel->setWordWrap(true); m_autoHole = new QSlider(Qt::Horizontal); m_autoHole->setRange(0, 100); m_autoHole->setValue(10);
    m_autoHole->setProperty("titleZh", QStringLiteral("忽略孔洞 (%)"));
    m_autoHole->setProperty("titleEn", QStringLiteral("Ignore Holes (%)"));
    m_autoHole->setProperty("valueLabel", QVariant::fromValue(m_autoHoleLabel));
    bindSliderLabelEdit(m_autoHoleLabel, m_autoHole);
    inner->addWidget(m_autoMinAreaLabel); inner->addWidget(m_autoMinArea);
    inner->addWidget(m_autoHoleLabel); inner->addWidget(m_autoHole);
    m_autoSegment = new QPushButton(AppLang::tr("自动一键分区", "Auto Segment"));
    inner->addWidget(m_autoSegment);
    m_autoMeshToggle = new QPushButton(AppLang::tr("开启全部自动区域网点", "Enable All Auto-Region Halftone"));
    m_autoMeshToggle->setToolTip(AppLang::tr("只切换自动创建区域的网孔灰度丝印开关。", "Toggles halftone silkscreen only for auto-created regions."));
    inner->addWidget(m_autoMeshToggle);
    connect(m_autoMeshToggle, &QPushButton::clicked, this, &MainWindow::toggleAutoMesh);
    auto updateAutoLabels = [this]() {
        m_autoMinAreaLabel->setText(AppLang::tr("最小区域面积: 大于图片 %1%", "Min Region Area: > %1% of image").arg(m_autoMinArea->value()));
        m_autoHoleLabel->setText(AppLang::tr("忽略孔洞: 小于外框面积 %1%", "Ignore Holes: < %1% of bbox").arg(m_autoHole->value()));
    };
    auto updateAutoTitle = [this]() { m_autoLabel->setText(AppLang::tr("自动分区（当前纳入阈值 %1；切到魔棒工具可调）", "Auto Segment (Tolerance %1; adjust via Magic Wand)").arg(m_wandTolerance->value())); };
    connect(m_wandTolerance, &QSlider::valueChanged, this, [updateAutoTitle](int) { updateAutoTitle(); });
    updateAutoTitle();
    connect(m_autoMinArea, &QSlider::valueChanged, this, [updateAutoLabels](int) { updateAutoLabels(); });
    connect(m_autoHole, &QSlider::valueChanged, this, [updateAutoLabels](int) { updateAutoLabels(); });
    connect(m_autoSegment, &QPushButton::clicked, this, &MainWindow::startAutoSegment);
    updateAutoLabels();
    m_regionOperation = new QComboBox;
    m_regionOperation->addItems({AppLang::tr("新增区域", "New Region"), AppLang::tr("增选", "Add"), AppLang::tr("减选", "Subtract")});
    m_regionOperation->setObjectName("regionOperation");
    connect(m_regionOperation, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() { cancelRegionGesture(); });
    inner->addWidget(m_regionOperation);
    m_regionHighlight = new QCheckBox(AppLang::tr("显示选区高光", "Highlight Selection")); m_regionHighlight->setChecked(true);
    connect(m_regionHighlight, &QCheckBox::toggled, this, [this]() { refreshRegionPreviews(); }); inner->addWidget(m_regionHighlight);
    m_regionBusy = new QLabel(AppLang::tr("正在计算选区…", "Computing selection...")); inner->addWidget(m_regionBusy);
    auto actions = new QGridLayout;
    auto action = [actions](const QString& text, int row, int col) {
        auto button = new QPushButton(text); actions->addWidget(button, row, col); return button;
    };
    m_regionRename = action(AppLang::tr("重命名", "Rename"), 0, 0); m_regionDelete = action(AppLang::tr("删除区域", "Delete"), 0, 1);
    m_regionReset = action(AppLang::tr("重置局部调整", "Reset Local"), 1, 0); m_regionCopy = action(AppLang::tr("复制局部调整", "Copy Local"), 1, 1);
    m_regionUndo = action(AppLang::tr("撤销", "Undo"), 2, 0); m_regionRedo = action(AppLang::tr("重做", "Redo"), 2, 1);
    inner->addLayout(actions); outer->addWidget(m_regionContent);
    m_collapsibleGroups.insert(group, m_regionContent); m_groupToggleCheckbox.insert(group, m_regionEnabled);
    group->installEventFilter(this);
    m_regionContent->setMaximumHeight(0); m_regionContent->hide();
    layout->insertWidget(1, group);
    connect(m_regionEnabled, &QCheckBox::toggled, this, &MainWindow::setRegionEditing);
    connect(m_regionRename, &QPushButton::clicked, this, [this]() {
        cancelRegionGesture(); const Region* item = m_regions.current(); if (!item) return;
        bool ok = false;
        const QString name = QInputDialog::getText(this, AppLang::tr("重命名此选区", "Rename Region"), AppLang::tr("区域名称", "Region Name"), QLineEdit::Normal, item->name, &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        if (name.size() > 100) { QMessageBox::warning(this, AppLang::tr("提示", "Notice"), AppLang::tr("区域名称最多 100 个字符。", "Region name must be at most 100 characters.")); return; }
        const Snapshot before = m_regions.snapshot(globalRegionParameters()); m_regions.current()->name = name;
        m_regions.record(before, globalRegionParameters()); refreshRegionUI(); syncArgsToJson();
    });
    connect(m_regionDelete, &QPushButton::clicked, this, [this]() {
        cancelRegionGesture(); if (!m_regions.current()) return;
        if (QMessageBox::question(this, AppLang::tr("删除区域", "Delete Region"), AppLang::tr("是否删除区域选择并将参数重置为全局？", "Delete this region and revert its parameters to global?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        const Snapshot before = m_regions.snapshot(globalRegionParameters());
        for (int i = 0; i < m_regions.items.size(); ++i) if (m_regions.items[i].id == m_regions.selected) { m_regions.items.removeAt(i); break; }
        m_regions.selected = 0; m_regions.record(before, globalRegionParameters(), true); refreshRegionUI(); updateProcess();
    });
    connect(m_regionReset, &QPushButton::clicked, this, [this]() {
        cancelRegionGesture(); if (!m_regions.current()) return;
        const Snapshot before = m_regions.snapshot(globalRegionParameters());
        m_regions.current()->offsets.values.fill(0);
        m_regions.current()->mesh = Mesh();
        m_regions.current()->edge = Edge();
        if (m_regions.record(before, globalRegionParameters())) { refreshRegionUI(); updateProcess(); }
    });
    connect(m_regionCopy, &QPushButton::clicked, this, [this]() {
        cancelRegionGesture(); if (!m_regions.current()) return;
        QDialog dialog(this); dialog.setWindowTitle(AppLang::tr("复制局部调整至", "Copy Local Settings To")); dialog.resize(300, 320);
        auto box = new QVBoxLayout(&dialog); auto targets = new QListWidget; targets->setSelectionMode(QAbstractItemView::MultiSelection);
        for (const Region& r : m_regions.items) if (r.id != m_regions.selected) {
            auto row = new QListWidgetItem(r.name, targets); row->setData(Qt::UserRole, r.id);
        }
        box->addWidget(targets); auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        box->addWidget(buttons); connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        const Region* source = m_regions.current();
        if (!source) return;
        const Parameters offsets = source->offsets;
        const Mesh mesh = source->mesh;
        const Edge edge = source->edge;
        const Snapshot before = m_regions.snapshot(globalRegionParameters());
        for (QListWidgetItem* row : targets->selectedItems()) for (Region& r : m_regions.items) {
            if (r.id != row->data(Qt::UserRole).toUInt()) continue;
            r.offsets = offsets;
            r.mesh = mesh;
            r.edge = edge;
        }
        if (m_regions.record(before, globalRegionParameters())) { refreshRegionUI(); updateProcess(); }
    });
    connect(m_regionUndo, &QPushButton::clicked, this, [this]() { undoRegionChange(false); });
    connect(m_regionRedo, &QPushButton::clicked, this, [this]() { undoRegionChange(true); });
    m_localRegionGroup = new QGroupBox(AppLang::tr("区域参数", "Region Parameters")); m_localRegionGroup->setObjectName("regionalControls");
    auto localOuter = new QVBoxLayout(m_localRegionGroup);
    auto localContent = new QWidget(m_localRegionGroup);
    auto localLayout = new QVBoxLayout(localContent);
    localLayout->setContentsMargins(0, 0, 0, 0); localOuter->addWidget(localContent);
    m_collapsibleGroups.insert(qobject_cast<QGroupBox*>(m_localRegionGroup), localContent);
    m_localRegionGroup->installEventFilter(this);

    m_localEdgeOverride = new QCheckBox(AppLang::tr("覆盖全局边缘设置", "Override Global Edge Settings"));
    m_localEdgeOverride->setObjectName(QStringLiteral("local_edgeOverrideGlobal"));
    m_localEdgeOverride->setToolTip(AppLang::tr("关闭时沿用全局边缘参数；上方的区域关闭选项仍然生效。", "When off, inherits global edge settings; the disable toggle above still applies."));
    m_localEdgeExcludeStroke = new QCheckBox(AppLang::tr("仅关闭本区域的描边 / 增强", "Disable Stroke / Enhance in Region"));
    m_localEdgeExcludeStroke->setObjectName(QStringLiteral("local_edgeExcludeStroke"));
    m_localEdgeExcludeStroke->setToolTip(AppLang::tr("不改变全局或其他区域，也不关闭本区域的曲线平滑。", "Does not affect global or other regions, and keeps curve smoothing active."));
    m_localEdgeDetail = new QWidget;
    auto edgeLayout = new QVBoxLayout(m_localEdgeDetail);
    edgeLayout->setContentsMargins(0, 0, 0, 0);
    m_localEdgeEnabled = new QCheckBox(AppLang::tr("启用本区域描边 / 增强", "Enable Stroke / Enhance in Region"));
    m_localEdgeEnabled->setObjectName(QStringLiteral("local_edgeEnabled"));
    edgeLayout->addWidget(m_localEdgeEnabled);
    m_localEdgeStrokeDetail = new QWidget;
    auto strokeLayout = new QVBoxLayout(m_localEdgeStrokeDetail);
    strokeLayout->setContentsMargins(0, 0, 0, 0);
    m_localEdgeModeLabel = new QLabel(AppLang::tr("边缘模式", "Edge Mode"));
    m_localEdgeMode = new QComboBox;
    m_localEdgeMode->setObjectName(QStringLiteral("local_edgeMode"));
    m_localEdgeMode->addItems({AppLang::tr("描边", "Stroke"), AppLang::tr("边缘增强", "Edge Enhance")});
    m_localEdgeModeLabel->setBuddy(m_localEdgeMode);
    strokeLayout->addWidget(m_localEdgeModeLabel);
    strokeLayout->addWidget(m_localEdgeMode);
    m_localEdgeUseMetal = new QCheckBox(AppLang::tr("使用金属勾线", "Use Metal Outline"));
    m_localEdgeUseMetal->setObjectName(QStringLiteral("local_edgeUseMetal"));
    strokeLayout->addWidget(m_localEdgeUseMetal);
    m_localEdgeExposeMetal = new QCheckBox(AppLang::tr("裸露金属勾线", "Expose Metal Outline"));
    m_localEdgeExposeMetal->setObjectName(QStringLiteral("local_edgeExposeMetal"));
    strokeLayout->addWidget(m_localEdgeExposeMetal);
    auto addEdgeSpin = [](QVBoxLayout* layout, const QString& text, const QString& name, int min, int max, QSpinBox*& spin, QLabel*& outLabel) {
        auto row = new QWidget;
        auto rowLayout = new QVBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        outLabel = new QLabel(text);
        outLabel->setWordWrap(true);
        spin = new QSpinBox;
        spin->setObjectName(name);
        spin->setRange(min, max);
        spin->setKeyboardTracking(false);
        spin->setSuffix(AppLang::tr(" 像素", " px"));
        outLabel->setBuddy(spin);
        rowLayout->addWidget(outLabel);
        rowLayout->addWidget(spin);
        layout->addWidget(row);
        return row;
    };
    m_localEdgeWidthRow = addEdgeSpin(strokeLayout, AppLang::tr("金属勾线线宽", "Metal Outline Width"), QStringLiteral("local_edgeWidth"), 1, 20, m_localEdgeWidth, m_localEdgeWidthLabel);
    edgeLayout->addWidget(m_localEdgeStrokeDetail);
    addEdgeSpin(edgeLayout, AppLang::tr("曲线边缘平滑半径", "Curve Smooth Radius"), QStringLiteral("local_edgeSmoothRadius"), 0, 12, m_localEdgeSmoothRadius, m_localEdgeSmoothLabel);
    m_localEdgeSmoothRadius->setSpecialValueText(AppLang::tr("关闭", "Off"));
    m_localEdgeSmoothRadius->setToolTip(AppLang::tr("独立于本区域描边 / 增强，0 表示关闭平滑。", "Independent of stroke/enhance; 0 disables smoothing."));

    const auto commitEdge = [this]() {
        if (m_isApplyingArgs || !m_regions.current()) return;
        cancelRegionGesture();
        const Parameters globals = globalRegionParameters();
        const Snapshot before = m_regions.snapshot(globals);
        Edge& edge = m_regions.current()->edge;
        edge.overrideGlobal = m_localEdgeOverride->isChecked();
        edge.excludeStroke = m_localEdgeExcludeStroke->isChecked();
        edge.enabled = m_localEdgeEnabled->isChecked();
        edge.mode = m_localEdgeMode->currentIndex();
        edge.useMetal = m_localEdgeUseMetal->isChecked();
        edge.width = m_localEdgeWidth->value();
        edge.exposeMetal = m_localEdgeExposeMetal->isChecked();
        edge.smoothRadius = m_localEdgeSmoothRadius->value();
        if (m_regions.record(before, globals)) updateProcess();
    };
    for (QCheckBox* check : {m_localEdgeOverride, m_localEdgeExcludeStroke, m_localEdgeEnabled, m_localEdgeUseMetal, m_localEdgeExposeMetal})
        connect(check, &QCheckBox::toggled, this, commitEdge);
    connect(m_localEdgeMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, commitEdge);
    for (QSpinBox* spin : {m_localEdgeWidth, m_localEdgeSmoothRadius})
        connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this, commitEdge);

    for (int p = 0; p < ParameterCount; ++p) {
        if (p == EdgeMin) {
            localLayout->addWidget(m_localEdgeExcludeStroke);
            localLayout->addWidget(m_localEdgeOverride);
            localLayout->addWidget(m_localEdgeDetail);
        }
        auto container = new QWidget; auto rowLayout = new QVBoxLayout(container); rowLayout->setContentsMargins(0, 0, 0, 0);
        auto label = new QLabel; label->setWordWrap(true); auto slider = new RegionSlider; slider->setRange(minimum(p), maximum(p));
        if (p == Gold) slider->setToolTip(AppLang::tr("拖到 -1：该区域全部开窗铺铜；拖到 360：该区域无金属（其他区域不受影响）", "Drag to -1: full copper & mask open; drag to 360: no metal (this region only)"));
        else if (p == Silk) slider->setToolTip(AppLang::tr("拖到 -1：该区域丝印全部触发；拖到 256：该区域丝印全部不触发（其他区域不受影响）", "Drag to -1: all silkscreen on; drag to 256: all silkscreen off (this region only)"));
        else if (p == Copper) slider->setToolTip(AppLang::tr("拖到 -1：该区域阻焊下铺铜全部触发；拖到 256：该区域全部不触发（其他区域不受影响）", "Drag to -1: all copper under mask on; drag to 256: all off (this region only)"));
        slider->setObjectName("local_" + key(p)); rowLayout->addWidget(label); rowLayout->addWidget(slider);
        slider->setProperty("valueLabel", QVariant::fromValue(label));
        slider->setProperty("regionParamIndex", p);
        bindSliderLabelEdit(label, slider);
        m_localRegionRows[p] = container; m_localRegionSliders[p] = slider; localLayout->addWidget(container);
        connect(slider, &QSlider::sliderPressed, this, [this, slider]() { beginRegionSlider(slider); });
        connect(slider, &QSlider::sliderReleased, this, [this, slider]() { endRegionSlider(slider); });
        connect(slider, &QSlider::valueChanged, this, [this, p, slider](int value) {
            if (!m_regions.current() || m_isApplyingArgs) return;
            cancelRegionGesture(); const Snapshot before = m_regions.snapshot(globalRegionParameters());
            const bool hasForceModes = (p == Gold || p == Silk || p == Copper);
            if (hasForceModes && value < 0) {
                m_regions.current()->offsets[p] = ForceAllOffset;
            } else if (hasForceModes && value >= maximum(p)) {
                m_regions.current()->offsets[p] = ForceNoneOffset;
            } else {
                m_regions.current()->offsets[p] = value - m_globalRegionSliders[p]->value();
            }
            ++m_regions.revision;
            if (!slider->isSliderDown()) m_regions.record(before, globalRegionParameters());
            refreshRegionUI();
            if (slider->isSliderDown()) m_progressiveRenderController.sliderValueChanged(m_origin.size()); else updateProcess();
        });
    }
    m_meshExclude = new QCheckBox(AppLang::tr("关闭本区域网点渲染", "Disable Halftone in Region"));
    m_meshExclude->setToolTip(AppLang::tr("勾选后即使开启了全局网点，本区域也不做网点渲染（例如眼睛等细节）。", "Disables halftone rendering in this region even when global halftone is enabled (e.g., eyes)."));
    localLayout->addWidget(m_meshExclude);
    m_meshEnabled = new QCheckBox(AppLang::tr("网孔灰度丝印（仅本区域）", "Halftone Silkscreen (Region Only)"));
    localLayout->addWidget(m_meshEnabled);
    m_meshDetail = new QWidget;
    auto meshLayout = new QVBoxLayout(m_meshDetail); meshLayout->setContentsMargins(0, 0, 0, 0);
    m_meshHintLabel = new QLabel(AppLang::tr("按源图亮度生成带孔丝印：越亮越实，越暗孔越大；不改变原图。", "Generates halftone silkscreen by source brightness without altering the source."));
    m_meshHintLabel->setWordWrap(true); meshLayout->addWidget(m_meshHintLabel);
    m_meshShapeLabel = new QLabel(AppLang::tr("孔洞形状:", "Hole Shape:"));
    meshLayout->addWidget(m_meshShapeLabel);
    m_meshShape = new QComboBox; m_meshShape->addItems({AppLang::tr("圆形孔洞", "Circle Holes"), AppLang::tr("方形孔洞", "Square Holes"), AppLang::tr("不规则圆点", "Irregular Dots"), AppLang::tr("不规则方块", "Irregular Squares")});
    meshLayout->addWidget(m_meshShape);
    m_meshArrangementLabel = new QLabel(AppLang::tr("排列方式:", "Arrangement:"));
    meshLayout->addWidget(m_meshArrangementLabel);
    m_meshArrangement = new QComboBox; m_meshArrangement->addItems({AppLang::tr("自适应灰度", "Adaptive Grayscale"), AppLang::tr("网格排列", "Grid"), AppLang::tr("交错排列", "Staggered"), AppLang::tr("散乱排列", "Scattered")});
    m_meshArrangement->setCurrentIndex(1);
    meshLayout->addWidget(m_meshArrangement);
    m_meshPolarityLabel = new QLabel(AppLang::tr("网点极性:", "Polarity:"));
    meshLayout->addWidget(m_meshPolarityLabel);
    m_meshPolarity = new QComboBox; m_meshPolarity->addItems({AppLang::tr("越亮越实心", "Brighter = Solid"), AppLang::tr("反转：越亮越透", "Inverted: Brighter = Open")});
    meshLayout->addWidget(m_meshPolarity);
    auto addMeshSlider = [this, meshLayout](const QString& titleZh, const QString& titleEn, int lo, int hi, int def) -> QSlider* {
        const QString title = AppLang::isEnglish() ? titleEn : titleZh;
        auto label = new QLabel(QString("%1: %2").arg(title).arg(def)); label->setWordWrap(true);
        auto s = new QSlider(Qt::Horizontal); s->setRange(lo, hi); s->setValue(def);
        s->setProperty("valueLabel", QVariant::fromValue(label)); s->setProperty("titleZh", titleZh); s->setProperty("titleEn", titleEn);
        bindSliderLabelEdit(label, s);
        meshLayout->addWidget(label); meshLayout->addWidget(s);
        connect(s, &QSlider::valueChanged, this, [this, s, label](int v) {
            label->setText(QString("%1: %2").arg(sliderTitle(s)).arg(v));
            if (m_isApplyingArgs || !m_regions.current()) return;
            if (s->isSliderDown()) meshUIChanged(true);
            else { const Snapshot before = m_regions.snapshot(globalRegionParameters()); meshUIChanged(false); m_regions.record(before, globalRegionParameters()); }
        });
        connect(s, &QSlider::sliderPressed, this, [this]() {
            if (m_isApplyingArgs || !m_regions.current()) return;
            m_sliderBefore.reset(new Snapshot(m_regions.snapshot(globalRegionParameters())));
            if (!m_origin.isNull()) m_progressiveRenderController.sliderPressed(m_origin.size());
        });
        connect(s, &QSlider::sliderReleased, this, [this]() {
            if (m_sliderBefore) { m_regions.record(*m_sliderBefore, globalRegionParameters()); m_sliderBefore.reset(); refreshRegionUI(); }
            if (!m_origin.isNull()) m_progressiveRenderController.sliderReleased(m_origin.size());
        });
        return s;
    };
    m_meshPitch = addMeshSlider(QStringLiteral("网孔间距 (像素)"), QStringLiteral("Dot Pitch (px)"), 2, 40, 8);
    m_meshAngle = addMeshSlider(QStringLiteral("排列角度"), QStringLiteral("Grid Angle"), 0, 90, 0);
    m_meshJitter = addMeshSlider(QStringLiteral("抖动灰度 (曝光)"), QStringLiteral("Exposure Bias"), -100, 100, 0);
    m_meshGrayMin = addMeshSlider(QStringLiteral("灰度下限 (%)"), QStringLiteral("Gray Min (%)"), 0, 100, 0);
    m_meshGrayMax = addMeshSlider(QStringLiteral("灰度上限 (%)"), QStringLiteral("Gray Max (%)"), 0, 100, 100);
    m_meshVariation = addMeshSlider(QStringLiteral("斑点起伏"), QStringLiteral("Dot Variation"), 0, 100, 0);
    localLayout->addWidget(m_meshDetail);
    auto commitMeshToggle = [this](int) {
        if (m_isApplyingArgs || !m_regions.current()) return;
        const Snapshot before = m_regions.snapshot(globalRegionParameters());
        meshUIChanged(false);
        m_regions.record(before, globalRegionParameters());
    };
    connect(m_meshExclude, &QCheckBox::toggled, this, [this](bool) { if (m_isApplyingArgs || !m_regions.current()) return; const Snapshot before = m_regions.snapshot(globalRegionParameters()); meshUIChanged(false); m_regions.record(before, globalRegionParameters()); });
    connect(m_meshEnabled, &QCheckBox::toggled, this, [this](bool) { if (m_isApplyingArgs || !m_regions.current()) return; const Snapshot before = m_regions.snapshot(globalRegionParameters()); meshUIChanged(false); m_regions.record(before, globalRegionParameters()); });
    connect(m_meshShape, QOverload<int>::of(&QComboBox::currentIndexChanged), this, commitMeshToggle);
    connect(m_meshArrangement, QOverload<int>::of(&QComboBox::currentIndexChanged), this, commitMeshToggle);
    if (m_meshPolarity) connect(m_meshPolarity, QOverload<int>::of(&QComboBox::currentIndexChanged), this, commitMeshToggle);
    m_meshDetail->hide();
    layout->insertWidget(3, m_localRegionGroup);
    auto undo = new QShortcut(QKeySequence::Undo, this); connect(undo, &QShortcut::activated, this, [this]() { undoRegionChange(false); });
    auto redo = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Y")), this); connect(redo, &QShortcut::activated, this, [this]() { undoRegionChange(true); });
    auto redoShift = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Z")), this); connect(redoShift, &QShortcut::activated, this, [this]() { undoRegionChange(true); });
    auto escape = new QShortcut(QKeySequence(Qt::Key_Escape), this); connect(escape, &QShortcut::activated, this, [this]() { setRegionTool(Tool::Select); });
    installEventFilter(this); m_regionUIReady = true; m_knownGlobals = globalRegionParameters(); refreshRegionUI();
}
void MainWindow::startAutoSegment() {
    if (m_origin.isNull() || m_autoSegmentJob) return;
    cancelRegionGesture();
    const int width = m_origin.width(), height = m_origin.height();
    // 手动区域作为障碍：自动区域不覆盖它们。
    QByteArray blocked(width * height, 0);
    for (const Region& region : m_regions.items) if (!region.autoCreated)
        for (const Span& span : region.spans)
            for (int x = span.begin; x < span.end; ++x) blocked[span.y * width + x] = 1;
    auto job = new AutoSegmentJob(m_origin, blocked, m_wandTolerance->value(), m_autoMinArea->value(), m_autoHole->value(), this);
    m_autoSegmentJob = job;
    job->completed = [this, job](const QVector<QVector<Span>>& found) {
        if (m_autoSegmentJob != job) return;
        m_autoSegmentJob.clear();
        if (found.isEmpty()) {
            refreshRegionUI();
            QMessageBox::information(this, AppLang::tr("自动分区", "Auto Segment"), AppLang::tr("没有找到大于面积阈值的连通区域。", "No connected regions larger than the area threshold were found."));
            return;
        }
        const Snapshot before = m_regions.snapshot(globalRegionParameters());
        QVector<Region> fresh;
        quint32 bestId = 0; int bestArea = -1, index = 0;
        // nextId() 只查 m_regions.items 里的已用 id；本循环的新区域先放在 fresh 里，
        // 若不自己记账，每次都会拿回同一个 id（实测 4 个自动区域全拿到 id=1，
        // 而 owners() 用 r.id 写像素归属 ⇒ 4 个区域在渲染里被当成同一个）。
        QSet<quint32> usedIds;
        for (const Region& existing : m_regions.items) usedIds.insert(existing.id);
        for (const QVector<Span>& spans : found) {
            if (spans.isEmpty()) continue;
            quint32 newId = 1;
            while (usedIds.contains(newId)) ++newId;
            usedIds.insert(newId);
            Region item; item.id = newId; item.autoCreated = true;
            item.name = AppLang::tr("自动区域 %1", "Auto Region %1").arg(++index);
            item.spans = spans;
            int area = 0; for (const Span& s : spans) area += s.end - s.begin;
            if (area > bestArea) { bestArea = area; bestId = item.id; }
            fresh.append(item);
        }
        if (fresh.isEmpty()) { refreshRegionUI(); return; }
        // 自动区域每次重建：移除旧的自动区域，保留手动区域。
        for (int i = m_regions.items.size() - 1; i >= 0; --i)
            if (m_regions.items[i].autoCreated) m_regions.items.removeAt(i);
        for (const Region& item : fresh) m_regions.items.append(item);
        m_regions.selected = bestId;
        m_regions.record(before, globalRegionParameters(), true);
        refreshRegionUI(); updateProcess();
    };
    job->failed = [this, job](const QString& error) {
        if (m_autoSegmentJob != job) return;
        m_autoSegmentJob.clear();
        refreshRegionUI();
        QMessageBox::warning(this, AppLang::tr("自动分区失败", "Auto Segment Failed"), error);
    };
    job->start();
    refreshRegionUI();
}

void MainWindow::toggleAutoMesh() {
    QVector<Region*> autos; bool anyOff = false;
    for (Region& r : m_regions.items) if (r.autoCreated) { autos.append(&r); if (!r.mesh.enabled) anyOff = true; }
    if (autos.isEmpty()) return;
    const bool target = anyOff;
    const Snapshot before = m_regions.snapshot(globalRegionParameters());
    for (Region* r : autos) r->mesh.enabled = target;
    ++m_regions.revision;
    if (m_regions.record(before, globalRegionParameters())) { refreshRegionUI(); updateProcess(); }
}

void MainWindow::meshUIChanged(bool dragging) {
    Region* region = m_regions.current();
    if (!region || m_isApplyingArgs) return;
    Mesh& mesh = region->mesh;
    mesh.excludeMesh = m_meshExclude && m_meshExclude->isChecked();
    mesh.enabled = m_meshEnabled->isChecked();
    mesh.shape = m_meshShape->currentIndex();
    mesh.arrangement = m_meshArrangement->currentIndex();
    mesh.pitch = m_meshPitch->value();
    mesh.angle = m_meshAngle->value();
    mesh.jitter = m_meshJitter->value();
    mesh.grayMin = m_meshGrayMin->value();
    mesh.grayMax = m_meshGrayMax->value();
    mesh.polarity = m_meshPolarity ? m_meshPolarity->currentIndex() : 0;
    mesh.variation = m_meshVariation ? m_meshVariation->value() : 0;
    ++m_regions.revision;
    if (m_meshEnabled) m_meshEnabled->setEnabled(!mesh.excludeMesh);
    if (m_meshDetail) m_meshDetail->setVisible(mesh.enabled && !mesh.excludeMesh);
    if (m_origin.isNull()) updateProcess();
    else if (dragging) m_progressiveRenderController.sliderValueChanged(m_origin.size());
    else updateProcess();
}

void MainWindow::refreshRegionUI() {
    if (!m_regionUIReady) return;
    QSignalBlocker listBlocker(m_regionList); m_regionList->clear();
    auto add = [this](quint32 id, const QString& name) {
        auto item = new QListWidgetItem(name, m_regionList); item->setToolTip(name); item->setData(Qt::UserRole, id);
        if (id == m_regions.selected) m_regionList->setCurrentItem(item);
    };
    add(0, AppLang::tr("全局", "Global")); for (const Region& r : m_regions.items) add(r.id, r.name);
    const Region* selected = m_regions.current(); const bool image = !m_origin.isNull();
    // 没有选中区域时整组禁用：只隐藏不禁用的话，自动化 ui_act 会因「折叠分组内控件」例外
    // 返回 ok 但实际什么都不做（设置器里 selected == nullptr 直接 return），调用方会误以为生效。
    m_localRegionGroup->setVisible(selected != nullptr);
    m_localRegionGroup->setEnabled(selected != nullptr);
    if (selected) {
        const QString fullTitle = AppLang::tr("区域参数：%1", "Region: %1").arg(selected->name);
        qobject_cast<QGroupBox*>(m_localRegionGroup)->setTitle(m_localRegionGroup->fontMetrics().elidedText(fullTitle, Qt::ElideRight, 220));
        m_localRegionGroup->setToolTip(fullTitle);
    }
    const Parameters globals = globalRegionParameters();
    const bool edgeActive = selected && selected->edge.resolvedAgainst(globalEdgeSettings()).enabled;
    const bool localEdgeOverride = selected && selected->edge.overrideGlobal;
    m_localEdgeDetail->setVisible(localEdgeOverride);
    m_localEdgeStrokeDetail->setVisible(localEdgeOverride && edgeActive);
    if (selected) {
        const Edge& edge = selected->edge;
        const QSignalBlocker overrideBlocker(m_localEdgeOverride), enabledBlocker(m_localEdgeEnabled), modeBlocker(m_localEdgeMode);
        const QSignalBlocker excludeBlocker(m_localEdgeExcludeStroke);
        const QSignalBlocker metalBlocker(m_localEdgeUseMetal), exposeBlocker(m_localEdgeExposeMetal);
        const QSignalBlocker widthBlocker(m_localEdgeWidth), smoothBlocker(m_localEdgeSmoothRadius);
        m_localEdgeOverride->setChecked(edge.overrideGlobal);
        m_localEdgeExcludeStroke->setChecked(edge.excludeStroke);
        m_localEdgeEnabled->setChecked(edge.enabled);
        m_localEdgeEnabled->setEnabled(!edge.excludeStroke);
        m_localEdgeMode->setCurrentIndex(edge.mode);
        m_localEdgeUseMetal->setChecked(edge.useMetal);
        m_localEdgeExposeMetal->setChecked(edge.exposeMetal);
        m_localEdgeWidth->setValue(edge.width);
        m_localEdgeSmoothRadius->setValue(edge.smoothRadius);
        m_localEdgeExposeMetal->setVisible(edge.useMetal);
        m_localEdgeWidthRow->setVisible(edge.useMetal && edge.mode == 0);
    }
    const bool colorSilk = isColorSilkMode();
    const bool doubleSided = isDoubleSidedMode();
    for (int p = 0; p < ParameterCount; ++p) {
        if (selected) {
            QSignalBlocker sliderBlocker(m_localRegionSliders[p]); const int value = effective(globals, *selected)[p];
            m_localRegionSliders[p]->setValue(value); m_localRegionSliders[p]->setBaseline(globals[p]);
            m_localRegionSliders[p]->property("valueLabel").value<QLabel*>()->setText(regionValueText(p, value));
        }
        bool show = true;
        if (p == Trans && doubleSided) show = false;
        if (p >= BareMin && p <= BareSimilarity) show = check_bareSubstrateEnable->isChecked() &&
            (p == BareSimilarity ? radio_bareSubstrateColor->isChecked() : radio_bareSubstrateGray->isChecked());
        if (p == EdgeMin || p == EdgeMax) show = edgeActive;
        m_localRegionRows[p]->setVisible(show);
        if (p == Silk) {
            m_localRegionSliders[p]->setEnabled(!colorSilk);
            if (QLabel* lbl = m_localRegionSliders[p]->property("valueLabel").value<QLabel*>())
                lbl->setEnabled(!colorSilk);
        }
    }
    if (m_meshEnabled) {
        const Region* meshRegion = m_regions.current();
        QSignalBlocker bEx(m_meshExclude);
        QSignalBlocker b0(m_meshEnabled), b1(m_meshShape), b2(m_meshArrangement);
        QSignalBlocker b3(m_meshPitch), b4(m_meshAngle), b5(m_meshJitter), b6(m_meshGrayMin), b7(m_meshGrayMax), b8(m_meshPolarity), b9(m_meshVariation);
        if (meshRegion) {
            if (m_meshExclude) {
                m_meshExclude->setChecked(meshRegion->mesh.excludeMesh);
                m_meshExclude->setEnabled(!colorSilk);
            }
            m_meshEnabled->setChecked(meshRegion->mesh.enabled);
            m_meshEnabled->setEnabled(!colorSilk && !meshRegion->mesh.excludeMesh);
            m_meshShape->setCurrentIndex(qBound(0, meshRegion->mesh.shape, 3));
            m_meshArrangement->setCurrentIndex(qBound(0, meshRegion->mesh.arrangement, 3));
            if (m_meshPolarity) m_meshPolarity->setCurrentIndex(qBound(0, meshRegion->mesh.polarity, 1));
            if (m_meshVariation) m_meshVariation->setValue(qBound(0, meshRegion->mesh.variation, 100));
            m_meshPitch->setValue(qBound(2, meshRegion->mesh.pitch, 40));
            m_meshAngle->setValue(qBound(0, meshRegion->mesh.angle, 90));
            m_meshJitter->setValue(qBound(-100, meshRegion->mesh.jitter, 100));
            m_meshGrayMin->setValue(qBound(0, meshRegion->mesh.grayMin, 100));
            m_meshGrayMax->setValue(qBound(0, meshRegion->mesh.grayMax, 100));
            m_meshDetail->setVisible(!colorSilk && meshRegion->mesh.enabled && !meshRegion->mesh.excludeMesh);
            m_meshDetail->setEnabled(!colorSilk);
        } else {
            if (m_meshExclude) {
                m_meshExclude->setChecked(false);
                m_meshExclude->setEnabled(!colorSilk);
            }
            m_meshEnabled->setEnabled(!colorSilk);
            m_meshDetail->hide();
        }
        for (QSlider* ms : {m_meshPitch, m_meshAngle, m_meshJitter, m_meshGrayMin, m_meshGrayMax, m_meshVariation})
            if (QLabel* l = ms->property("valueLabel").value<QLabel*>())
                l->setText(QString("%1: %2").arg(sliderTitle(ms)).arg(ms->value()));
    }

    QSignalBlocker toolBlocker(m_regionToolCombo);
    m_regionToolCombo->setEnabled(image); m_regionToolCombo->setCurrentIndex(int(m_regionTool));
    m_regionList->setEnabled(image); m_regionOperation->setEnabled(image);
    m_regionBrushControls->setVisible(m_regionTool == Tool::Brush); m_regionWandControls->setVisible(m_regionTool == Tool::Wand || m_regionTool == Tool::SmartLasso);
    m_wandGlobal->setVisible(m_regionTool == Tool::Wand);
    m_regionBusy->setVisible(!m_regionJob.isNull() || !m_autoSegmentJob.isNull());
    m_regionRename->setEnabled(selected); m_regionDelete->setEnabled(selected); m_regionReset->setEnabled(selected);
    m_regionCopy->setEnabled(selected && m_regions.items.size() > 1);
    m_autoSegment->setEnabled(image && m_autoSegmentJob.isNull() && m_regionJob.isNull());
    int autoCount = 0; bool autoAllOn = true;
    for (const Region& r : m_regions.items) if (r.autoCreated) { ++autoCount; if (!r.mesh.enabled) autoAllOn = false; }
    m_autoMeshToggle->setVisible(autoCount > 0 && !colorSilk);
    m_autoMeshToggle->setText(autoAllOn ? AppLang::tr("关闭全部自动区域网点", "Disable All Auto-Region Halftone") : AppLang::tr("开启全部自动区域网点", "Enable All Auto-Region Halftone"));
    m_autoMeshToggle->setEnabled(autoCount > 0 && !colorSilk);
    m_regionUndo->setEnabled(m_regions.undoCount()); m_regionRedo->setEnabled(m_regions.redoCount());
    if (m_regionEditing) l_composite->setCursor(m_regionTool == Tool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
    else l_composite->unsetCursor();
}
void MainWindow::beginRegionSlider(QSlider* slider) {
    // 所有经 createSlider 创建的参数滑块都统一在这里开启一次渐进交互（普通滑块不做区域历史记录）。
    if (!m_origin.isNull()) m_progressiveRenderController.sliderPressed(m_origin.size());
    if (!m_regionUIReady) return;
    bool regional = false;
    for (int p = 0; p < ParameterCount; ++p) if (slider == m_globalRegionSliders[p] || slider == m_localRegionSliders[p]) regional = true;
    if (!regional) return;
    cancelRegionGesture(); m_sliderBefore.reset(new Snapshot(m_regions.snapshot(globalRegionParameters()))); m_historySlider = slider;
}
void MainWindow::endRegionSlider(QSlider* slider) {
    if (m_historySlider == slider && m_sliderBefore) {
        m_regions.record(*m_sliderBefore, globalRegionParameters()); m_sliderBefore.reset(); m_historySlider.clear();
        m_knownGlobals = globalRegionParameters(); refreshRegionUI();
    }
    if (!m_origin.isNull()) m_progressiveRenderController.sliderReleased(m_origin.size());
}
void MainWindow::trackGlobalRegionSlider(QSlider* slider) {
    if (!m_regionUIReady || m_isApplyingArgs) return;
    bool tracked = false; for (QSlider* s : m_globalRegionSliders) if (s == slider) tracked = true;
    if (!tracked) return;
    cancelRegionGesture();
    if (!slider->isSliderDown()) {
        Snapshot before = m_regions.snapshot(m_knownGlobals); m_regions.record(before, globalRegionParameters());
    }
    m_knownGlobals = globalRegionParameters(); refreshRegionUI();
}
void MainWindow::undoRegionChange(bool redo) {
    if (!m_regionUIReady || m_origin.isNull()) return;
    cancelRegionGesture(); if (m_historySlider) endRegionSlider(m_historySlider);
    Parameters globals = globalRegionParameters();
    if (!m_regions.restoreHistory(redo, globals)) return;
    setGlobalRegionParameters(globals); refreshRegionUI(); updateProcess();
}
void MainWindow::setRegionEditing(bool enabled) {
    cancelRegionGesture(); m_regionEditing = enabled; m_isPlacing = false; m_isPanningPreview = false;
    m_regionTool = Tool::Select; toggleContent(m_regionContent, enabled); refreshRegionUI(); refreshRegionPreviews();
}
void MainWindow::setRegionTool(Tool tool) { cancelRegionGesture(); m_regionTool = tool; refreshRegionUI(); refreshRegionPreviews(); }
void MainWindow::selectRegion(quint32 id) {
    cancelRegionGesture(); if (m_historySlider) endRegionSlider(m_historySlider);
    m_regions.selected = id; refreshRegionUI(); refreshRegionPreviews();
}
void MainWindow::cancelRegionGesture() {
    if (m_regionJob) { m_regionJob->cancel(); m_regionJob.clear(); }
    if (m_autoSegmentJob) { m_autoSegmentJob->cancel(); m_autoSegmentJob.clear(); }
    m_gestureActive = false; m_regionSelectPanning = false; m_regionStartButton = Qt::NoButton;
    m_gesturePoints.clear(); m_gesturePath = QPainterPath();
    if (m_regionPressLabel && QWidget::mouseGrabber() == m_regionPressLabel) m_regionPressLabel->releaseMouse();
    m_regionPressLabel.clear();
    if (m_regionBusy) m_regionBusy->hide();
    scheduleRegionOverlay();
}
void MainWindow::startRegionSelection(const QPoint& point, Operation operation, const QPainterPath* geometry) {
    if (m_origin.isNull() || m_regionJob || (operation != Operation::New && !m_regions.current())) return;
    const Snapshot before = m_regions.snapshot(globalRegionParameters()); const quint64 revision = m_regions.revision;
    auto job = new SelectionJob(before, m_origin.size(), operation, this); m_regionJob = job;
    job->completed = [this, job, before, revision, operation](const QVector<Span>& spans) {
        if (m_regionJob != job || m_regions.revision != revision) return;
        m_regionJob.clear();
        if (operation == Operation::New && !spans.isEmpty()) {
            Region item; item.id = m_regions.nextId(); item.name = AppLang::tr("区域 %1", "Region %1").arg(item.id); item.spans = spans;
            m_regions.items.append(item); m_regions.selected = item.id;
        } else if (operation != Operation::New && m_regions.current()) {
            if (spans.isEmpty()) {
                for (int i = 0; i < m_regions.items.size(); ++i) if (m_regions.items[i].id == m_regions.selected) { m_regions.items.removeAt(i); break; }
                m_regions.selected = 0;
            } else m_regions.current()->spans = spans;
        }
        const bool changed = m_regions.record(before, globalRegionParameters(), true);
        refreshRegionUI(); if (changed) updateProcess(); else { syncArgsToJson(); refreshRegionPreviews(); }
    };
    job->failed = [this, job](const QString& error) {
        if (m_regionJob != job) return;
        m_regionJob.clear(); refreshRegionUI(); QMessageBox::warning(this, AppLang::tr("选区失败", "Selection Failed"), error);
    };
    refreshRegionUI();
    if (geometry) { if (m_regionTool == Tool::SmartLasso) job->startSmartLasso(m_origin, *geometry, m_wandTolerance->value()); else job->startGeometry(*geometry); } else job->startWand(m_origin, point, m_wandTolerance->value(), m_wandGlobal->isChecked());
}
bool MainWindow::regionPoint(QLabel* label, const QPointF& pos, QPointF& result, bool outside) const {
    if (m_origin.isNull() || !label || label->size().isEmpty()) return false;
    double zoom = m_previewZoom; QPointF pan = m_previewPan;
    if (label != l_composite) { const PreviewState state = m_layerPreviewStates.value(label); zoom = state.zoom; pan = state.pan; }
    const bool backMirror = isDoubleSidedMode() && (activeSideIndex() == 1);
    const BoardShape::PixelGeometry pg = BoardShape::resolvePixelGeometry(currentBoardShape(), m_origin.size(), backMirror);
    const int dispW = (pg.width > 0) ? pg.width : m_origin.width();
    const int dispH = (pg.height > 0) ? pg.height : m_origin.height();
    const double scale = qMin(double(label->width()) / dispW, double(label->height()) / dispH) * zoom;
    const QSizeF extent(dispW * scale, dispH * scale);
    const QPointF top((label->width() - extent.width()) / 2 + pan.x(), (label->height() - extent.height()) / 2 + pan.y());
    const QRectF draw(top, extent);
    if (!outside && !draw.contains(pos)) return false;
    const double cx = (pos.x() - top.x()) / scale - double(pg.padLeft);
    const double cy = (pos.y() - top.y()) / scale - double(pg.padTop);
    result = QPointF(qBound(0.0, cx, m_origin.width() - 0.001),
        qBound(0.0, cy, m_origin.height() - 0.001));
    return true;
}
void MainWindow::updateGesturePath() {
    if (m_gesturePoints.isEmpty()) return;
    QPainterPath path;
    if (m_regionTool == Tool::Rectangle) {
        const QPointF first(std::floor(m_gesturePoints.first().x()), std::floor(m_gesturePoints.first().y()));
        const QPointF last(std::floor(m_gesturePoints.last().x()), std::floor(m_gesturePoints.last().y()));
        const QRectF rect(first, last); const QRectF normalized = rect.normalized();
        path.addRect(QRectF(normalized.topLeft(), normalized.size() + QSizeF(1, 1)));
    } else {
        path.setFillRule(Qt::WindingFill);
        path.moveTo(m_gesturePoints.first()); for (int i = 1; i < m_gesturePoints.size(); ++i) path.lineTo(m_gesturePoints[i]);
        if (m_regionTool == Tool::Brush) {
            QPainterPathStroker stroke; stroke.setWidth(m_regionBrushSize->value()); stroke.setCapStyle(Qt::RoundCap); stroke.setJoinStyle(Qt::RoundJoin);
            path = stroke.createStroke(path);
            path.setFillRule(Qt::WindingFill);
            path.addEllipse(m_gesturePoints.first(), m_regionBrushSize->value() / 2.0, m_regionBrushSize->value() / 2.0);
        } else path.closeSubpath();
    }
    m_gesturePath = path;
}
bool MainWindow::handleRegionEvent(QLabel* label, QEvent* event) {
    if (!m_regionEditing || m_origin.isNull() || isViewing2DBacklitBack()) return false;
    if (event->type() == QEvent::UngrabMouse && (m_gestureActive || m_regionSelectPanning)) { cancelRegionGesture(); return false; }
    if (event->type() == QEvent::MouseButtonPress) {
        auto mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::MiddleButton) return false;
        if (m_gestureActive || m_regionSelectPanning || m_regionJob) return true;
        QPointF point; if (!regionPoint(label, mouse->pos(), point)) return mouse->button() == Qt::LeftButton;
        if (m_regionTool == Tool::Select || label != l_composite) {
            if (mouse->button() != Qt::LeftButton) return false;
            m_regionPressPos = mouse->pos(); m_regionPressLabel = label; m_regionSelectPanning = true;
            m_regionSelectDragged = false; m_regionStartButton = Qt::LeftButton; label->grabMouse(); return true;
        }
        Operation op = m_regions.current() ? Operation(m_regionOperation->currentIndex()) : Operation::New;
        if (mouse->button() == Qt::RightButton) {
            if (op == Operation::New || !m_regions.current()) return false;
            op = op == Operation::Add ? Operation::Subtract : Operation::Add;
        } else if (mouse->button() != Qt::LeftButton) return false;
        if (op != Operation::New && !m_regions.current()) return true;
        m_regionStartButton = mouse->button(); m_gestureOperation = op; m_regionPressLabel = label;
        if (m_regionTool == Tool::Wand) { startRegionSelection(QPoint(int(point.x()), int(point.y())), op); return true; }
        m_gestureActive = true; m_gesturePoints = {point}; updateGesturePath(); label->grabMouse(); scheduleRegionOverlay(); return true;
    }
    if (event->type() == QEvent::MouseMove) {
        auto mouse = static_cast<QMouseEvent*>(event);
        if (m_regionSelectPanning && m_regionPressLabel == label) {
            const QPoint delta = mouse->pos() - m_regionPressPos;
            if (m_regionSelectDragged || delta.manhattanLength() >= QApplication::startDragDistance()) {
                m_regionSelectDragged = true; m_regionPressPos = mouse->pos();
                if (label == l_composite) m_previewPan += delta; else m_layerPreviewStates[label].pan += delta;
                label->setCursor(Qt::ClosedHandCursor); refreshRegionPreviews();
            }
            return true;
        }
        if (m_gestureActive && m_regionPressLabel == label) {
            QPointF point; regionPoint(label, mouse->pos(), point, true);
            if (m_regionTool == Tool::Rectangle) { if (m_gesturePoints.size() == 1) m_gesturePoints.append(point); else m_gesturePoints[1] = point; }
            else m_gesturePoints.append(point);
            updateGesturePath(); scheduleRegionOverlay(); return true;
        }
    }
    if (event->type() == QEvent::MouseButtonRelease) {
        auto mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() != m_regionStartButton) return m_gestureActive || m_regionSelectPanning;
        if (m_regionSelectPanning) {
            const bool dragged = m_regionSelectDragged; m_regionSelectPanning = false;
            if (!dragged) {
                QPointF point;
                if (regionPoint(label, mouse->pos(), point)) {
                    const auto& owners = m_regions.owners(m_origin.size());
                    selectRegion(owners[int(point.y()) * m_origin.width() + int(point.x())]);
                }
            }
            cancelRegionGesture(); refreshRegionUI(); refreshRegionPreviews(); return true;
        }
        if (m_gestureActive) {
            const QPainterPath path = m_gesturePath; const Operation op = m_gestureOperation;
            cancelRegionGesture(); startRegionSelection(QPoint(), op, &path); return true;
        }
        if (m_regionJob && m_regionTool == Tool::Wand) { m_regionStartButton = Qt::NoButton; return true; }
    }
    return false;
}
void MainWindow::scheduleRegionOverlay() {
    if (!m_regionUIReady || m_overlayQueued) return;
    m_overlayQueued = true; QTimer::singleShot(0, this, [this]() { m_overlayQueued = false; refreshRegionPreviews(); });
}
void MainWindow::refreshRegionPreviews() {
    if (!m_regionUIReady || m_origin.isNull()) return;
    if (l_composite->isVisible()) updateCompositePreview(current2DDisplayComposite());
    for (auto it = m_layerPreviewKeys.begin(); it != m_layerPreviewKeys.end(); ++it)
        if (it.key()->isVisible()) updateLayerPreview(it.key(), m_previewLayers.value(it.value()), m_layerPreviewStates[it.key()]);
}
void MainWindow::paintRegionOverlay(QPainter& painter, const QRectF& target) {
    if (!m_regionUIReady || m_origin.isNull() || target.isEmpty()) return;
    const bool selected = m_regionHighlight->isChecked() && m_regions.current();
    if (!selected && !m_gestureActive) return;

    const bool backMirror = isDoubleSidedMode() && (activeSideIndex() == 1);
    const BoardShape::PixelGeometry pg = BoardShape::resolvePixelGeometry(currentBoardShape(), m_origin.size(), backMirror);
    const QRectF artTarget = (pg.holeExternalTab && pg.width > 0 && pg.height > 0 && pg.artWidth > 0 && pg.artHeight > 0)
        ? QRectF(target.left() + (double(pg.padLeft) / double(pg.width)) * target.width(),
                 target.top() + (double(pg.padTop) / double(pg.height)) * target.height(),
                 (double(pg.artWidth) / double(pg.width)) * target.width(),
                 (double(pg.artHeight) / double(pg.height)) * target.height())
        : target;

    const QRect visible = artTarget.toAlignedRect().intersected(painter.viewport());
    if (visible.isEmpty()) return;
    QImage live;
    if (m_gestureActive) {
        live = QImage(visible.size(), QImage::Format_ARGB32_Premultiplied); live.fill(Qt::transparent);
        QPainter raster(&live); raster.translate(artTarget.topLeft() - visible.topLeft());
        raster.scale(artTarget.width() / m_origin.width(), artTarget.height() / m_origin.height());
        raster.fillPath(m_gesturePath, Qt::white);
    }
    QImage overlay(visible.size(), QImage::Format_ARGB32_Premultiplied); overlay.fill(Qt::transparent);
    const QVector<quint32>* owners = m_regions.items.isEmpty() ? nullptr : &m_regions.owners(m_origin.size());
    const int width = m_origin.width(), height = m_origin.height();
    const int vw = visible.width(), vh = visible.height();
    // 仅绘制高对比度外/内双层边框，不给选区内部叠蓝色半透明底色，
    // 避免把沉金（尤其是拉到 -1 全部开窗铺铜）等真实工艺颜色染偏。
    QByteArray selMask(selected ? vw * vh : 0, 0);
    for (int y = 0; y < vh; ++y) {
        auto row = reinterpret_cast<QRgb*>(overlay.scanLine(y));
        const QRgb* liveRow = live.isNull() ? nullptr : reinterpret_cast<const QRgb*>(live.constScanLine(y));
        const int sy = qBound(0, int((visible.y() + y + 0.5 - artTarget.y()) * height / artTarget.height()), height - 1);
        char* maskRow = selected ? selMask.data() + y * vw : nullptr;
        for (int x = 0; x < vw; ++x) {
            const int sx = qBound(0, int((visible.x() + x + 0.5 - artTarget.x()) * width / artTarget.width()), width - 1);
            const int p = sy * width + sx; const quint32 owner = owners ? owners->at(p) : 0;
            if (maskRow && owner == m_regions.selected) maskRow[x] = 1;
            if (liveRow && qAlpha(liveRow[x])) {
                const bool allowed = m_gestureOperation == Operation::Subtract ? owner == m_regions.selected && owner != 0 :
                    (!owner || (m_gestureOperation == Operation::Add && owner == m_regions.selected));
                // 实时轮廓也遵守互斥归属，不把其他区域误显示为待新增像素。
                if (allowed) row[x] = m_gestureOperation == Operation::Subtract ? qPremultiply(qRgba(255, 90, 100, 100)) : qPremultiply(qRgba(70, 230, 150, 100));
            }
        }
    }
    if (selected) {
        const QRgb innerBorder = qPremultiply(qRgba(80, 215, 255, 245));
        const QRgb outerBorder = qPremultiply(qRgba(10, 25, 45, 195));
        const char* m = selMask.constData();
        for (int y = 0; y < vh; ++y) {
            auto row = reinterpret_cast<QRgb*>(overlay.scanLine(y));
            const int base = y * vw;
            for (int x = 0; x < vw; ++x) {
                if (row[x] != 0) continue; // 实时手势叠加层优先
                const bool cur = m[base + x] != 0;
                const bool nL = (x > 0) ? (m[base + x - 1] != 0) : false;
                const bool nR = (x + 1 < vw) ? (m[base + x + 1] != 0) : false;
                const bool nU = (y > 0) ? (m[base - vw + x] != 0) : false;
                const bool nD = (y + 1 < vh) ? (m[base + vw + x] != 0) : false;
                if (cur) {
                    if (!nL || !nR || !nU || !nD) row[x] = innerBorder;
                } else {
                    if (nL || nR || nU || nD) row[x] = outerBorder;
                }
            }
        }
    }
    painter.drawImage(visible.topLeft(), overlay);
}
