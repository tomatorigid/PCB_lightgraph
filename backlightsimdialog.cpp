#include "backlightsimdialog.h"
#include "applang.h"
#include "jlcedacli.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFrame>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLinearGradient>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <cmath>

class VoltageSweepChartWidget : public QWidget
{
public:
    explicit VoltageSweepChartWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setMinimumHeight(215);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    }

    void setData(const QVector<BacklightCircuit::VoltageSweepPoint>& pts, double nominalV, bool isUsb) {
        m_pts = pts;
        m_nominalV = nominalV;
        m_isUsb = isUsb;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF full = rect().adjusted(2, 2, -2, -2);
        p.setPen(QPen(QColor(0x3D, 0x3D, 0x3D), 1.0));
        p.setBrush(QColor(0x23, 0x23, 0x23));
        p.drawRoundedRect(full, 8, 8);

        const QRectF plot(full.left() + 62, full.top() + 48, full.width() - 124, full.height() - 80);
        if (plot.width() < 60 || plot.height() < 50) return;

        QFont titleF = font();
        titleF.setPointSizeF(9.5);
        titleF.setBold(true);
        p.setFont(titleF);
        p.setPen(QColor(0xF3, 0xF3, 0xF3));
        p.drawText(QRectF(full.left() + 14, full.top() + 6, 300, 20), Qt::AlignLeft | Qt::AlignVCenter,
                   m_isUsb
                       ? AppLang::tr("供电电压扫描曲线（USB 4.5V ~ 5.25V）", "Supply Voltage Sweep (USB 4.5V - 5.25V)")
                       : AppLang::tr("锂电放电电压扫描曲线（3.0V ~ 4.2V）", "Li-Po Discharge Sweep (3.0V - 4.2V)"));

        QFont legF = font();
        legF.setPointSizeF(8.5);
        p.setFont(legF);
        auto drawLegendItem = [&](double x, const QColor& col, const QString& txt) {
            p.setPen(QPen(col, 2.2));
            p.drawLine(QPointF(x, full.top() + 16), QPointF(x + 16, full.top() + 16));
            p.setPen(QColor(0xDC, 0xDC, 0xDC));
            p.drawText(QRectF(x + 21, full.top() + 6, 115, 20), Qt::AlignLeft | Qt::AlignVCenter, txt);
        };
        drawLegendItem(full.right() - 375, QColor(0x60, 0xCD, 0xFF), AppLang::tr("总电流 (mA)", "Total I (mA)"));
        drawLegendItem(full.right() - 255, QColor(0x6C, 0xCB, 0x5F), AppLang::tr("最亮支路 (%)", "Max Bright (%)"));
        drawLegendItem(full.right() - 130, QColor(0xF0, 0xC3, 0x6D), AppLang::tr("最暗支路 (%)", "Min Bright (%)"));

        if (m_pts.size() < 2) {
            p.setPen(QColor(0xA0, 0xA0, 0xA0));
            p.drawText(plot, Qt::AlignCenter, AppLang::tr("尚未布灯，无电压扫描数据", "No LEDs placed yet"));
            return;
        }

        const double vMin = m_pts.first().vSupply;
        const double vMax = m_pts.last().vSupply;
        double iMax = 20.0;
        double bMax = 120.0;
        for (const auto& pt : m_pts) {
            iMax = qMax(iMax, pt.totalCurrentMa * 1.15);
            bMax = qMax(bMax, pt.maxLedRelBrightnessPct * 1.10);
        }
        iMax = std::ceil(iMax / 20.0) * 20.0;
        bMax = std::ceil(bMax / 20.0) * 20.0;

        auto xForV = [&](double v) {
            return plot.left() + (v - vMin) / qMax(1e-6, vMax - vMin) * plot.width();
        };
        auto yForI = [&](double cur) {
            return plot.bottom() - qBound(0.0, cur / iMax, 1.0) * plot.height();
        };
        auto yForB = [&](double br) {
            return plot.bottom() - qBound(0.0, br / bMax, 1.0) * plot.height();
        };

        QFont axF = font();
        axF.setPointSizeF(8.0);
        p.setFont(axF);
        for (int g = 0; g <= 4; ++g) {
            const double frac = double(g) / 4.0;
            const double y = plot.bottom() - frac * plot.height();
            p.setPen(QPen(QColor(0x36, 0x36, 0x36), 1.0, g == 0 ? Qt::SolidLine : Qt::DashLine));
            p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));

            p.setPen(QColor(0x9E, 0xCB, 0xFF));
            p.drawText(QRectF(full.left() + 4, y - 9, 54, 18), Qt::AlignRight | Qt::AlignVCenter,
                       QStringLiteral("%1").arg(int(std::round(iMax * frac))));

            p.setPen(QColor(0xB8, 0xE6, 0xB2));
            p.drawText(QRectF(plot.right() + 6, y - 9, 52, 18), Qt::AlignLeft | Qt::AlignVCenter,
                       QStringLiteral("%1%").arg(int(std::round(bMax * frac))));
        }

        for (int g = 0; g <= 5; ++g) {
            const double frac = double(g) / 5.0;
            const double v = vMin + (vMax - vMin) * frac;
            const double x = xForV(v);
            p.setPen(QPen(QColor(0x36, 0x36, 0x36), 1.0, Qt::DotLine));
            p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
            p.setPen(QColor(0xA8, 0xA8, 0xA8));
            p.drawText(QRectF(x - 24, plot.bottom() + 5, 48, 18), Qt::AlignCenter,
                       QStringLiteral("%1V").arg(v, 0, 'f', 2));
        }

        p.setPen(QColor(0x9E, 0xCB, 0xFF));
        p.drawText(QRectF(full.left() + 4, plot.top() - 18, 54, 15), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("mA"));
        p.setPen(QColor(0xB8, 0xE6, 0xB2));
        p.drawText(QRectF(plot.right() + 6, plot.top() - 18, 54, 15), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Rel %"));

        if (m_nominalV >= vMin && m_nominalV <= vMax) {
            const double nx = xForV(m_nominalV);
            p.setPen(QPen(QColor(0x9A, 0x9A, 0x9A, 180), 1.2, Qt::DashLine));
            p.drawLine(QPointF(nx, plot.top()), QPointF(nx, plot.bottom()));
            p.setPen(QColor(0xF3, 0xF3, 0xF3));
            p.drawText(QRectF(nx - 42, plot.top() + 2, 84, 16), Qt::AlignCenter,
                       QStringLiteral("Nom %1V").arg(m_nominalV, 0, 'f', 1));
        }

        QPainterPath iPath, iFill, bMaxPath, bMinPath;
        for (int i = 0; i < m_pts.size(); ++i) {
            const QPointF pi(xForV(m_pts[i].vSupply), yForI(m_pts[i].totalCurrentMa));
            const QPointF pbx(xForV(m_pts[i].vSupply), yForB(m_pts[i].maxLedRelBrightnessPct));
            const QPointF pbn(xForV(m_pts[i].vSupply), yForB(m_pts[i].minLedRelBrightnessPct));
            if (i == 0) {
                iPath.moveTo(pi);
                iFill.moveTo(pi.x(), plot.bottom());
                iFill.lineTo(pi);
                bMaxPath.moveTo(pbx);
                bMinPath.moveTo(pbn);
            } else {
                iPath.lineTo(pi);
                iFill.lineTo(pi);
                bMaxPath.lineTo(pbx);
                bMinPath.lineTo(pbn);
            }
        }
        iFill.lineTo(xForV(m_pts.last().vSupply), plot.bottom());
        iFill.closeSubpath();

        QLinearGradient fillGrad(plot.topLeft(), plot.bottomLeft());
        fillGrad.setColorAt(0.0, QColor(0x60, 0xCD, 0xFF, 64));
        fillGrad.setColorAt(1.0, QColor(0x60, 0xCD, 0xFF, 4));
        p.setPen(Qt::NoPen);
        p.setBrush(fillGrad);
        p.drawPath(iFill);

        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0x60, 0xCD, 0xFF), 2.2));
        p.drawPath(iPath);
        p.setPen(QPen(QColor(0x6C, 0xCB, 0x5F), 1.8));
        p.drawPath(bMaxPath);
        p.setPen(QPen(QColor(0xF0, 0xC3, 0x6D), 1.8, Qt::DashLine));
        p.drawPath(bMinPath);
    }

private:
    QVector<BacklightCircuit::VoltageSweepPoint> m_pts;
    double m_nominalV = 5.0;
    bool m_isUsb = true;
};

namespace {

QFrame* makeKpiCard(const QString& title, QLabel*& outValLabel, QWidget* parent) {
    auto* card = new QFrame(parent);
    card->setObjectName(QStringLiteral("fluentKpiCard"));
    card->setStyleSheet(QStringLiteral(
        "QFrame#fluentKpiCard { background-color: #232323; border: 1px solid #3D3D3D; border-radius: 8px; }"));
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(12, 9, 12, 9);
    lay->setSpacing(3);
    auto* lblT = new QLabel(title, card);
    lblT->setStyleSheet(QStringLiteral("QLabel { color: #A8A8A8; font-size: 11px; background: transparent; }"));
    outValLabel = new QLabel(QStringLiteral("--"), card);
    outValLabel->setWordWrap(true);
    outValLabel->setStyleSheet(QStringLiteral("QLabel { color: #F3F3F3; font-size: 13px; font-weight: bold; background: transparent; }"));
    lay->addWidget(lblT);
    lay->addWidget(outValLabel);
    return card;
}

QJsonObject buildEdaDriverPayload(
    const BacklightCircuit::CircuitDesign& design,
    const BoardShapeConfig& boardShape,
    const QString& projectName)
{
    QJsonObject payload = design.toJson();
    payload.insert(QStringLiteral("projectName"), projectName);
    const int refPx = 400;
    const double aspect = design.boardPhysicalMm.width() / qMax(1.0, design.boardPhysicalMm.height());
    const QSize refSz(aspect >= 1.0 ? refPx : qMax(64, int(std::round(refPx * aspect))),
                      aspect >= 1.0 ? qMax(64, int(std::round(refPx / aspect))) : refPx);
    const QPolygonF poly = BoardShape::buildUnifiedOutlinePolygon(boardShape, refSz, false);
    QJsonArray olArr;
    for (const QPointF& pt : poly) {
        const double xMm = pt.x() / double(qMax(1, refSz.width())) * design.boardPhysicalMm.width();
        const double yMm = pt.y() / double(qMax(1, refSz.height())) * design.boardPhysicalMm.height();
        olArr.append(QJsonArray{std::round(xMm * 100.0) / 100.0, std::round(yMm * 100.0) / 100.0});
    }
    payload.insert(QStringLiteral("outlinePointsMm"), olArr);
    return payload;
}

} // namespace

BacklightSimDialog::BacklightSimDialog(
    const BacklightCircuit::CircuitDesign& design,
    const QImage& bottomMask,
    const QImage& copperMask,
    const BoardShapeConfig& boardShape,
    const QVector<LEDStrip>& leds,
    const QString& defaultProjectName,
    QWidget* parent)
    : QDialog(parent)
    , m_design(design)
    , m_bottomMask(bottomMask)
    , m_copperMask(copperMask)
    , m_boardShape(boardShape)
    , m_leds(leds)
    , m_defaultProjectName(defaultProjectName.trimmed().isEmpty() ? QStringLiteral("Backlight_Driver") : defaultProjectName.trimmed())
{
    setObjectName(QStringLiteral("backlightSimDialog"));
    setWindowTitle(AppLang::tr("嘉立创 EDA 背光驱动电路生成与 2D PCB 热/电仿真",
                               "JLCEDA Driver PCB Generator & 2D PCB Thermal / Circuit Simulation"));
    resize(1080, 750);
    setMinimumSize(920, 620);

    buildUi();
    rerunSimulation();
}

BacklightSimDialog::~BacklightSimDialog() {
    // 窗口关闭时释放本弹窗创建的 CLI 会话句柄，但保留用户可见的嘉立创 EDA 窗口
    if (m_ownsEdaSession && !m_edaSessionId.isEmpty() && !m_jlcExePath.isEmpty()) {
        JlcEdaCli::releaseSessionAsync(m_jlcExePath, m_edaSessionId, false);
    }
}

void BacklightSimDialog::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 12);
    root->setSpacing(10);

    // 顶部两步式工作流栏（严格保持原生 Fluent 中性深灰风格）
    auto* topBar = new QFrame(this);
    topBar->setObjectName(QStringLiteral("simTopControlBar"));
    topBar->setStyleSheet(QStringLiteral(
        "QFrame#simTopControlBar { background-color: #232323; border: 1px solid #3D3D3D; border-radius: 8px; }"));
    auto* topV = new QVBoxLayout(topBar);
    topV->setContentsMargins(12, 8, 12, 8);
    topV->setSpacing(8);

    // 第一行：嘉立创 EDA 两步核心流程按钮
    auto* row1 = new QHBoxLayout;
    row1->setSpacing(8);

    m_btnBuildInEda = new QPushButton(
        AppLang::tr("① 在嘉立创 EDA 中生成并打开原理图与 PCB", "1. Build & Open Schematic + PCB in JLCEDA Pro"),
        topBar);
    m_btnBuildInEda->setObjectName(QStringLiteral("btnOpenDriverInEda"));
    m_btnBuildInEda->setProperty("accent", true);

    m_btnSyncFromEda = new QPushButton(
        AppLang::tr("② 同步嘉立创当前 PCB 并重新仿真", "2. Sync Live PCB from JLCEDA & Re-Simulate"),
        topBar);
    m_btnSyncFromEda->setObjectName(QStringLiteral("btnSyncDriverFromEda"));

    m_btnExport = new QPushButton(
        AppLang::tr("导出 BOM / CPL / SPICE / 热力图...", "Export BOM / CPL / SPICE / Maps..."),
        topBar);
    m_btnExport->setObjectName(QStringLiteral("btnExportStage2"));

    row1->addWidget(m_btnBuildInEda);
    row1->addWidget(m_btnSyncFromEda);
    row1->addStretch();
    row1->addWidget(m_btnExport);
    topV->addLayout(row1);

    // 第二行：实时工况调节参数
    auto* row2 = new QHBoxLayout;
    row2->setSpacing(12);

    auto* pwmLbl = new QLabel(AppLang::tr("PWM 调光占空比:", "PWM Duty:"), topBar);
    pwmLbl->setStyleSheet(QStringLiteral("QLabel { color: #DCDCDC; background: transparent; }"));
    m_pwmSlider = new QSlider(Qt::Horizontal, topBar);
    m_pwmSlider->setObjectName(QStringLiteral("simPwmDutySlider"));
    m_pwmSlider->setRange(5, 100);
    m_pwmSlider->setValue(100);
    m_pwmSlider->setFixedWidth(140);
    m_pwmValLabel = new QLabel(QStringLiteral("100%"), topBar);
    m_pwmValLabel->setFixedWidth(40);
    m_pwmValLabel->setStyleSheet(QStringLiteral("QLabel { color: #60CDFF; font-weight: bold; background: transparent; }"));

    auto* batLbl = new QLabel(AppLang::tr("电池容量 (mAh):", "Battery (mAh):"), topBar);
    batLbl->setStyleSheet(QStringLiteral("QLabel { color: #DCDCDC; background: transparent; }"));
    m_batCapSpin = new QSpinBox(topBar);
    m_batCapSpin->setObjectName(QStringLiteral("simBatteryMahSpin"));
    m_batCapSpin->setRange(100, 10000);
    m_batCapSpin->setSingleStep(100);
    m_batCapSpin->setValue(1000);
    m_batCapSpin->setFixedWidth(104);

    m_chkChargingHeat = new QCheckBox(AppLang::tr("含充电芯片发热（边充边亮最坏态）", "Include Charger IC Heat (Worst Case)"), topBar);
    m_chkChargingHeat->setObjectName(QStringLiteral("simChargingHeatCheck"));
    const bool isBat = (m_design.config.powerMode == BacklightAssemblyConfig::BatteryLiPo);
    m_chkChargingHeat->setChecked(isBat);
    m_chkChargingHeat->setVisible(isBat);

    row2->addWidget(pwmLbl);
    row2->addWidget(m_pwmSlider);
    row2->addWidget(m_pwmValLabel);
    row2->addSpacing(6);
    row2->addWidget(batLbl);
    row2->addWidget(m_batCapSpin);
    row2->addSpacing(6);
    row2->addWidget(m_chkChargingHeat);
    row2->addStretch();
    topV->addLayout(row2);
    root->addWidget(topBar);

    // 嘉立创 EDA 实时进度/同步状态条
    m_edaStatusBox = new QFrame(this);
    m_edaStatusBox->setObjectName(QStringLiteral("simEdaProgressBox"));
    m_edaStatusBox->setStyleSheet(QStringLiteral(
        "QFrame#simEdaProgressBox { background-color: #232323; border: 1px solid #3D3D3D; border-radius: 6px; }"));
    auto* epLay = new QHBoxLayout(m_edaStatusBox);
    epLay->setContentsMargins(10, 6, 10, 6);
    epLay->setSpacing(10);
    m_edaStatusLabel = new QLabel(m_edaStatusBox);
    m_edaStatusLabel->setStyleSheet(QStringLiteral("QLabel { color: #DCDCDC; font-size: 12px; background: transparent; }"));
    m_edaProgressBar = new QProgressBar(m_edaStatusBox);
    m_edaProgressBar->setRange(0, 100);
    m_edaProgressBar->setFixedWidth(210);
    epLay->addWidget(m_edaStatusLabel, 1);
    epLay->addWidget(m_edaProgressBar);
    m_edaStatusBox->hide();
    root->addWidget(m_edaStatusBox);

    connect(m_pwmSlider, &QSlider::valueChanged, this, [this](int v) {
        m_pwmValLabel->setText(QStringLiteral("%1%").arg(v));
        rerunSimulation();
    });
    connect(m_batCapSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        rerunSimulation();
    });
    connect(m_chkChargingHeat, &QCheckBox::toggled, this, [this](bool) {
        rerunSimulation();
    });
    connect(m_btnBuildInEda, &QPushButton::clicked, this, &BacklightSimDialog::onBuildInJlcEdaClicked);
    connect(m_btnSyncFromEda, &QPushButton::clicked, this, &BacklightSimDialog::onSyncFromJlcEdaClicked);
    connect(m_btnExport, &QPushButton::clicked, this, &BacklightSimDialog::onExportClicked);

    // 主 Tab 区域（3 个纯粹聚焦的标签页，移除本软件内的假原理图预览）
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("tabBacklightSim"));
    root->addWidget(m_tabs, 1);

    // ================= Tab 1: 2D PCB 空间热仿真 =================
    auto* tabTh = new QWidget(m_tabs);
    auto* tThRoot = new QVBoxLayout(tabTh);
    tThRoot->setContentsMargins(10, 10, 10, 10);
    tThRoot->setSpacing(8);

    m_thermalStack = new QStackedWidget(tabTh);

    // Page 0：引导先在嘉立创 EDA 中放好真实原理图与带元件的 PCB
    auto* gatePage = new QWidget(m_thermalStack);
    auto* gateLay = new QVBoxLayout(gatePage);
    gateLay->setContentsMargins(20, 20, 20, 20);
    gateLay->addStretch(1);

    auto* gateCard = new QFrame(gatePage);
    gateCard->setObjectName(QStringLiteral("thermalGateCard"));
    gateCard->setMinimumWidth(780);
    gateCard->setMaximumWidth(860);
    gateCard->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    gateCard->setStyleSheet(QStringLiteral(
        "QFrame#thermalGateCard { background-color: #232323; border: 1px solid #3D3D3D; border-radius: 10px; }"));
    auto* gcLay = new QVBoxLayout(gateCard);
    gcLay->setContentsMargins(28, 24, 28, 24);
    gcLay->setSpacing(14);

    auto* gcTitle = new QLabel(
        AppLang::tr("请先在嘉立创 EDA 中生成并放好带元件的 PCB", "Place Real Circuit & PCB in JLCEDA Pro First"),
        gateCard);
    gcTitle->setStyleSheet(QStringLiteral("QLabel { color: #F3F3F3; font-size: 16px; font-weight: bold; background: transparent; }"));

    auto makeStepLine = [&](const QString& text, const QString& color) {
        auto* lb = new QLabel(text, gateCard);
        lb->setWordWrap(true);
        lb->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        lb->setFixedWidth(724);
        lb->setStyleSheet(QStringLiteral("QLabel { color: %1; font-size: 13px; background: transparent; }").arg(color));
        lb->setMinimumHeight(lb->heightForWidth(724) + 6);
        return lb;
    };
    auto* gcIntro = makeStepLine(
        AppLang::tr("原理图与真实封装布局直接在嘉立创 EDA 专业版中查看与编辑，2D PCB 热仿真基于真实摆好器件的 PCB 进行：",
                    "Schematics and real PCB footprints live inside JLCEDA Pro, and 2D PCB thermal simulation runs on the actual placed PCB:"),
        QStringLiteral("#B8B8B8"));
    auto* gcStep1 = makeStepLine(
        AppLang::tr("① 点击下方按钮，自动调用嘉立创 EDA 创建工程、放置立创官方真实原理图符号并连线、导入 PCB 封装并按物理坐标摆好器件与铜柱孔；",
                    "1. Click below to build the real LCSC schematic, import footprints to PCB, and place all components, outline & standoff holes in JLCEDA Pro;"),
        QStringLiteral("#E0E0E0"));
    auto* gcStep2 = makeStepLine(
        AppLang::tr("② 完成后会自动回读嘉立创 PCB 的真实器件坐标，并立即解锁 2D PCB 温度场热仿真；",
                    "2. Once built, live PCB component coordinates are read back from JLCEDA Pro to unlock the 2D PCB thermal simulation;"),
        QStringLiteral("#E0E0E0"));
    auto* gcStep3 = makeStepLine(
        AppLang::tr("③ 后续在嘉立创 EDA 里拖动任何芯片或电阻位置后，点击顶部「② 同步嘉立创当前 PCB 并重新仿真」即可刷新热场！",
                    "3. Anytime you move a component in JLCEDA Pro, click Step 2 above to re-sync coordinates and refresh the thermal map!"),
        QStringLiteral("#E0E0E0"));

    auto* gcBtnRow = new QHBoxLayout;
    gcBtnRow->setSpacing(10);
    auto* btnGateBuild = new QPushButton(
        AppLang::tr("① 在嘉立创 EDA 中生成原理图与 PCB", "1. Build Schematic & PCB in JLCEDA"),
        gateCard);
    btnGateBuild->setProperty("accent", true);
    connect(btnGateBuild, &QPushButton::clicked, this, &BacklightSimDialog::onBuildInJlcEdaClicked);

    auto* btnGateSync = new QPushButton(
        AppLang::tr("② 从已打开的嘉立创 PCB 同步", "2. Sync Open JLCEDA PCB"),
        gateCard);
    connect(btnGateSync, &QPushButton::clicked, this, &BacklightSimDialog::onSyncFromJlcEdaClicked);

    auto* btnOffline = new QPushButton(
        AppLang::tr("离线预估预览（无 EDA 时）", "Offline Estimate"),
        gateCard);
    btnOffline->setObjectName(QStringLiteral("btnThermalOfflinePreview"));
    connect(btnOffline, &QPushButton::clicked, this, [this]() {
        m_allowOfflineEstimate = true;
        rerunSimulation();
    });

    gcBtnRow->addWidget(btnGateBuild);
    gcBtnRow->addWidget(btnGateSync);
    gcBtnRow->addStretch();
    gcBtnRow->addWidget(btnOffline);

    gcLay->addWidget(gcTitle);
    gcLay->addWidget(gcIntro);
    gcLay->addWidget(gcStep1);
    gcLay->addWidget(gcStep2);
    gcLay->addWidget(gcStep3);
    gcLay->addSpacing(8);
    gcLay->addLayout(gcBtnRow);
    gateLay->addWidget(gateCard, 0, Qt::AlignHCenter);
    gateLay->addStretch(1);
    m_thermalStack->addWidget(gatePage);

    // Page 1：2D PCB 真实温度场热力图界面
    auto* mapPage = new QWidget(m_thermalStack);
    auto* mapPageLay = new QVBoxLayout(mapPage);
    mapPageLay->setContentsMargins(0, 0, 0, 0);
    mapPageLay->setSpacing(8);

    m_thermalSourceBadge = new QLabel(mapPage);
    m_thermalSourceBadge->setStyleSheet(QStringLiteral(
        "QLabel { color: #F0C36D; background-color: #2B2418; border: 1px solid #6B5227; border-radius: 6px; padding: 5px 10px; font-size: 12px; }"));
    mapPageLay->addWidget(m_thermalSourceBadge);

    auto* tThLay = new QHBoxLayout;
    tThLay->setSpacing(12);

    auto* leftTh = new QVBoxLayout;
    leftTh->setSpacing(8);
    m_thermalMapLabel = new QLabel(mapPage);
    m_thermalMapLabel->setAlignment(Qt::AlignCenter);
    m_thermalMapLabel->setMinimumSize(480, 390);
    m_thermalMapLabel->setStyleSheet(QStringLiteral(
        "QLabel { background-color: #1E1E1E; border: 1px solid #3D3D3D; border-radius: 8px; color: #A0A0A0; }"));
    leftTh->addWidget(m_thermalMapLabel, 1);

    m_thermalLegendBar = new QLabel(mapPage);
    m_thermalLegendBar->setAlignment(Qt::AlignCenter);
    m_thermalLegendBar->setFixedHeight(26);
    m_thermalLegendBar->setStyleSheet(QStringLiteral(
        "QLabel { color: #FFFFFF; font-size: 11px; font-weight: bold; border-radius: 6px; border: 1px solid #3D3D3D; "
        "background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #161038, stop:0.25 #52188a, stop:0.50 #b22276, stop:0.75 #ee6624, stop:1 #d9a014); }"));
    leftTh->addWidget(m_thermalLegendBar);
    tThLay->addLayout(leftTh, 3);

    auto* rightTh = new QVBoxLayout;
    rightTh->setSpacing(10);
    rightTh->addWidget(makeKpiCard(AppLang::tr("PCB 最高热点温度 (T_max)", "Peak PCB Temp (T_max)"), m_thMaxVal, mapPage));
    rightTh->addWidget(makeKpiCard(AppLang::tr("最热器件与耗散功率", "Hottest Component"), m_thHotspotVal, mapPage));
    rightTh->addWidget(makeKpiCard(AppLang::tr("整板平均温度 (T_avg)", "Average PCB Temp"), m_thAvgVal, mapPage));
    rightTh->addWidget(makeKpiCard(AppLang::tr("环境基准与散热边界", "Ambient & Boundary"), m_thAmbientVal, mapPage));

    m_thAdviceLabel = new QLabel(mapPage);
    m_thAdviceLabel->setWordWrap(true);
    m_thAdviceLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_thAdviceLabel->setStyleSheet(QStringLiteral(
        "QLabel { color: #DCDCDC; background-color: #232323; border: 1px solid #3D3D3D; border-radius: 8px; padding: 10px 12px; font-size: 12px; }"));
    rightTh->addWidget(m_thAdviceLabel, 1);
    tThLay->addLayout(rightTh, 2);

    mapPageLay->addLayout(tThLay, 1);
    m_thermalStack->addWidget(mapPage);
    tThRoot->addWidget(m_thermalStack, 1);

    m_tabs->addTab(tabTh, AppLang::tr("1. 2D PCB 空间热仿真", "1. 2D PCB Thermal Sim"));

    // ================= Tab 2: 电路曲线与支路核算 =================
    auto* tabCkt = new QWidget(m_tabs);
    auto* t1Lay = new QVBoxLayout(tabCkt);
    t1Lay->setContentsMargins(10, 10, 10, 10);
    t1Lay->setSpacing(10);

    auto* kpiRow = new QHBoxLayout;
    kpiRow->setSpacing(10);
    kpiRow->addWidget(makeKpiCard(AppLang::tr("标称供电与总电流", "Nominal Supply & Current"), m_kpiPowerVal, tabCkt));
    kpiRow->addWidget(makeKpiCard(AppLang::tr("整板功耗与 PCB 最高热点", "Power & Peak PCB Temp"), m_kpiThermalVal, tabCkt));
    kpiRow->addWidget(makeKpiCard(AppLang::tr("续航估算 (满亮 / 50%)", "Est. Runtime (100% / 50%)"), m_kpiRuntimeVal, tabCkt));
    kpiRow->addWidget(makeKpiCard(AppLang::tr("器件与网络统计", "Components & Nets"), m_kpiBomVal, tabCkt));
    t1Lay->addLayout(kpiRow);

    m_warnBanner = new QLabel(tabCkt);
    m_warnBanner->setWordWrap(true);
    m_warnBanner->setStyleSheet(QStringLiteral(
        "QLabel { color: #F0C36D; background-color: #2B2418; border: 1px solid #6B5227; border-radius: 6px; padding: 7px 10px; font-size: 12px; }"));
    m_warnBanner->hide();
    t1Lay->addWidget(m_warnBanner);

    m_sweepChart = new VoltageSweepChartWidget(tabCkt);
    t1Lay->addWidget(m_sweepChart);

    m_branchTable = new QTableWidget(tabCkt);
    m_branchTable->setColumnCount(8);
    m_branchTable->setHorizontalHeaderLabels({
        AppLang::tr("光源位号", "LED Ref"),
        AppLang::tr("颜色", "Color"),
        AppLang::tr("限流电阻", "Resistor"),
        AppLang::tr("阻值 (Ω)", "Ohm"),
        AppLang::tr("正向压降 (V)", "Vf (V)"),
        AppLang::tr("支路电流 (mA)", "I (mA)"),
        AppLang::tr("峰值功耗 / 额定", "Peak / Rated"),
        AppLang::tr("余量 / 状态", "Margin / Status")
    });
    m_branchTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_branchTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_branchTable->setAlternatingRowColors(true);
    m_branchTable->verticalHeader()->setVisible(false);
    m_branchTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    t1Lay->addWidget(m_branchTable, 1);

    m_tabs->addTab(tabCkt, AppLang::tr("2. 电路曲线与支路核算", "2. Circuit & Branches"));

    // ================= Tab 3: 光学均匀度热力图与 BOM / CPL =================
    auto* tabOptBom = new QWidget(m_tabs);
    auto* t3Lay = new QVBoxLayout(tabOptBom);
    t3Lay->setContentsMargins(10, 10, 10, 10);
    t3Lay->setSpacing(8);

    auto* splitter = new QSplitter(Qt::Vertical, tabOptBom);

    // 上半：光学均匀度热力图 + 关键光学指标
    auto* optTop = new QWidget(splitter);
    auto* optLay = new QHBoxLayout(optTop);
    optLay->setContentsMargins(0, 0, 0, 0);
    optLay->setSpacing(10);

    auto* heatCol = new QVBoxLayout;
    heatCol->setSpacing(6);
    m_heatmapLabel = new QLabel(optTop);
    m_heatmapLabel->setAlignment(Qt::AlignCenter);
    m_heatmapLabel->setMinimumSize(400, 260);
    m_heatmapLabel->setStyleSheet(QStringLiteral(
        "QLabel { background-color: #1E1E1E; border: 1px solid #3D3D3D; border-radius: 8px; color: #A0A0A0; }"));
    heatCol->addWidget(m_heatmapLabel, 1);

    auto* optLegend = new QLabel(optTop);
    optLegend->setAlignment(Qt::AlignCenter);
    optLegend->setFixedHeight(24);
    optLegend->setStyleSheet(QStringLiteral(
        "QLabel { color: #FFFFFF; font-size: 11px; font-weight: bold; border-radius: 6px; border: 1px solid #3D3D3D; "
        "background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1a237e, stop:0.28 #0284c7, stop:0.55 #15803d, stop:0.78 #b45309, stop:1 #b91c1c); }"));
    optLegend->setText(AppLang::tr("朗伯体透光照度：暗区 0% ◀━━━━━━━━▶ 峰值 100%   |   ○ LED / — 灯丝",
                                   "Lambertian Flux: Dark 0% ◀━━━━━━━━▶ Peak 100%   |   ○ LED / — Filament"));
    heatCol->addWidget(optLegend);
    optLay->addLayout(heatCol, 3);

    auto* optRight = new QVBoxLayout;
    optRight->setSpacing(8);
    optRight->addWidget(makeKpiCard(AppLang::tr("透光区照度均匀度", "Optical Uniformity"), m_optUniformVal, optTop));
    optRight->addWidget(makeKpiCard(AppLang::tr("峰值 / 均值亮斑比", "Hotspot Ratio"), m_optHotspotVal, optTop));
    optRight->addWidget(makeKpiCard(AppLang::tr("暗区占比 (<25% 峰值)", "Dark Area (<25%)"), m_optDarkVal, optTop));
    m_optAdviceLabel = new QLabel(optTop);
    m_optAdviceLabel->setWordWrap(true);
    m_optAdviceLabel->setStyleSheet(QStringLiteral(
        "QLabel { color: #DCDCDC; background-color: #232323; border: 1px solid #3D3D3D; border-radius: 8px; padding: 8px 10px; font-size: 11px; }"));
    optRight->addWidget(m_optAdviceLabel, 1);
    optLay->addLayout(optRight, 2);

    // 下半：嘉立创 SMT BOM / 真实同步后的 CPL / SPICE 网表
    auto* dataTabs = new QTabWidget(splitter);

    m_bomTable = new QTableWidget(dataTabs);
    m_bomTable->setColumnCount(5);
    m_bomTable->setHorizontalHeaderLabels({
        QStringLiteral("Comment"),
        QStringLiteral("Designator"),
        QStringLiteral("Footprint"),
        QStringLiteral("LCSC Part #"),
        AppLang::tr("数量", "Qty")
    });
    m_bomTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_bomTable->setAlternatingRowColors(true);
    m_bomTable->verticalHeader()->setVisible(false);
    m_bomTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    dataTabs->addTab(m_bomTable, AppLang::tr("嘉立创 SMT BOM 表", "JLCPCB SMT BOM"));

    m_cplTable = new QTableWidget(dataTabs);
    m_cplTable->setColumnCount(5);
    m_cplTable->setHorizontalHeaderLabels({
        QStringLiteral("Designator"),
        QStringLiteral("Mid X (mm)"),
        QStringLiteral("Mid Y (mm)"),
        QStringLiteral("Layer"),
        QStringLiteral("Rotation (°)")
    });
    m_cplTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_cplTable->setAlternatingRowColors(true);
    m_cplTable->verticalHeader()->setVisible(false);
    m_cplTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    dataTabs->addTab(m_cplTable, AppLang::tr("SMT 贴片坐标 (CPL)", "SMT Placement (CPL)"));

    m_spiceEdit = new QPlainTextEdit(dataTabs);
    m_spiceEdit->setReadOnly(true);
    QFont monoF(QStringLiteral("Consolas"));
    monoF.setStyleHint(QFont::Monospace);
    monoF.setPointSize(9);
    m_spiceEdit->setFont(monoF);
    dataTabs->addTab(m_spiceEdit, AppLang::tr("SPICE 网表 (.cir)", "SPICE Netlist (.cir)"));

    splitter->addWidget(optTop);
    splitter->addWidget(dataTabs);
    splitter->setSizes({320, 230});
    t3Lay->addWidget(splitter, 1);

    m_tabs->addTab(tabOptBom, AppLang::tr("3. 光学热力图与 BOM / CPL", "3. Optical & BOM / CPL"));

    // 底部关闭行
    auto* botLay = new QHBoxLayout;
    auto* noteLbl = new QLabel(
        AppLang::tr("原理图与真实封装布局直接在嘉立创 EDA 专业版中查看与编辑；修改 PCB 器件位置后点「② 同步嘉立创当前 PCB」即可实时重算 2D 热场。",
                    "Edit schematics & footprints directly in JLCEDA Pro; click Step 2 after moving parts in JLCEDA to re-run the 2D PCB thermal simulation."),
        this);
    noteLbl->setStyleSheet(QStringLiteral("QLabel { color: #9A9A9A; font-size: 12px; }"));
    auto* btnClose = new QPushButton(AppLang::tr("关闭", "Close"), this);
    connect(btnClose, &QPushButton::clicked, this, &QDialog::accept);
    botLay->addWidget(noteLbl, 1);
    botLay->addWidget(btnClose);
    root->addLayout(botLay);
}

void BacklightSimDialog::setInitialEdaSync(const QString& exePath,
                                           const QString& sessionId,
                                           const QString& projectName,
                                           const QJsonArray& liveComps) {
    if (!exePath.isEmpty()) m_jlcExePath = exePath;
    if (!sessionId.isEmpty()) m_edaSessionId = sessionId;
    if (!liveComps.isEmpty()) {
        applyLiveEdaComponents(liveComps, projectName);
        rerunSimulation();
    }
}

void BacklightSimDialog::applyLiveEdaComponents(const QJsonArray& liveComps, const QString& projName) {
    int updated = 0;
    QMap<QString, QJsonObject> byRef;
    for (const QJsonValue& v : liveComps) {
        const QJsonObject o = v.toObject();
        const QString ref = o.value(QStringLiteral("refDes")).toString().trimmed();
        if (!ref.isEmpty()) byRef.insert(ref, o);
    }
    for (auto& c : m_design.components) {
        if (!byRef.contains(c.refDes)) continue;
        const QJsonObject o = byRef.value(c.refDes);
        c.xMm = o.value(QStringLiteral("xMm")).toDouble(c.xMm);
        c.yMm = o.value(QStringLiteral("yMm")).toDouble(c.yMm);
        const QString sd = o.value(QStringLiteral("side")).toString();
        if (sd == QStringLiteral("Top") || sd == QStringLiteral("Bottom")) c.side = sd;
        c.rotationDeg = o.value(QStringLiteral("rotationDeg")).toDouble(c.rotationDeg);
        ++updated;
    }
    m_syncedFromEda = (updated > 0);
    m_edaSyncedCompCount = updated;
    if (!projName.isEmpty()) m_edaProjectName = projName;
}

void BacklightSimDialog::rerunSimulation() {
    const double duty = m_pwmSlider ? double(m_pwmSlider->value()) : 100.0;
    const int batMah = m_batCapSpin ? m_batCapSpin->value() : 1000;
    const bool isBat = (m_design.config.powerMode == BacklightAssemblyConfig::BatteryLiPo);
    const bool incChg = isBat && m_chkChargingHeat && m_chkChargingHeat->isChecked();
    m_sim = BacklightCircuit::runSimulation(
        m_design, m_bottomMask, m_copperMask, m_boardShape, m_leds, duty, batMah, incChg);

    populateThermalTab();
    populateCircuitTab();
    populateOpticalAndBomTab();
}

void BacklightSimDialog::populateThermalTab() {
    if (!m_syncedFromEda && !m_allowOfflineEstimate) {
        m_thermalStack->setCurrentIndex(0);
        return;
    }
    m_thermalStack->setCurrentIndex(1);

    if (m_syncedFromEda) {
        m_thermalSourceBadge->setStyleSheet(QStringLiteral(
            "QLabel { color: #6CCB5F; background-color: #1F2B21; border: 1px solid #39623D; border-radius: 6px; padding: 5px 10px; font-size: 12px; font-weight: bold; }"));
        m_thermalSourceBadge->setText(AppLang::tr(
            "✓ 已基于嘉立创 EDA 真实 PCB 布局运行热仿真（工程：%1 · 已同步 %2 个实放器件坐标）",
            "✓ Thermal map synced from live JLCEDA Pro PCB (Project: %1 · %2 placed components)")
            .arg(m_edaProjectName.isEmpty() ? m_defaultProjectName : m_edaProjectName)
            .arg(m_edaSyncedCompCount));
    } else {
        m_thermalSourceBadge->setStyleSheet(QStringLiteral(
            "QLabel { color: #F0C36D; background-color: #2B2418; border: 1px solid #6B5227; border-radius: 6px; padding: 5px 10px; font-size: 12px; }"));
        m_thermalSourceBadge->setText(AppLang::tr(
            "⚠ 当前为离线规划坐标预估模式：建议点击顶部「① 在嘉立创 EDA 中生成原理图与 PCB」放好真实封装后再同步精算。",
            "⚠ Offline planned-layout estimate: click Step 1 above to place real footprints in JLCEDA Pro for exact PCB thermal simulation."));
    }

    const auto& th = m_sim.thermal;
    if (!th.valid || th.thermalMapImage.isNull()) {
        m_thermalMapLabel->setPixmap(QPixmap());
        m_thermalMapLabel->setText(AppLang::tr("暂无 PCB 热仿真数据", "No PCB thermal data available"));
        return;
    }

    const QPixmap pm = QPixmap::fromImage(th.thermalMapImage).scaled(
        540, 410, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    m_thermalMapLabel->setText(QString());
    m_thermalMapLabel->setPixmap(pm);

    m_thermalLegendBar->setText(AppLang::tr(
        "PCB 红外温度场：%1°C ◀━━━━━━━━ 1oz 双面敷铜 FR-4 稳态导热 ━━━━━━━━▶ %2°C   |   实线=正面光源  虚线=背面驱动",
        "PCB Thermal Field: %1°C ◀━━━━━━━━ 1oz 2-Layer FR-4 Steady-State ━━━━━━━━▶ %2°C   |   Solid=Top LED  Dashed=Bottom Driver")
        .arg(th.ambientTempC, 0, 'f', 0)
        .arg(qMax(th.ambientTempC + 8.0, th.maxTempC), 0, 'f', 1));

    m_thMaxVal->setText(QStringLiteral("%1 °C  (ΔT +%2 °C)")
        .arg(th.maxTempC, 0, 'f', 1).arg(th.maxDeltaTC, 0, 'f', 1));
    m_thHotspotVal->setText(th.hotspotDetail.isEmpty() ? th.hotspotRefDes : th.hotspotDetail);
    m_thAvgVal->setText(QStringLiteral("%1 °C").arg(th.avgTempC, 0, 'f', 1));
    m_thAmbientVal->setText(AppLang::tr("室温 %1°C · 铜柱间隙 %2mm%3", "Ambient %1°C · Gap %2mm%3")
        .arg(th.ambientTempC, 0, 'f', 0)
        .arg(m_design.config.standoffHeightMm, 0, 'f', 1)
        .arg(th.includeChargingHeat ? AppLang::tr(" · 边充边亮", " · Charging+On") : QString()));

    QString adv = AppLang::tr("2D PCB 热设计评估：\n\n", "2D PCB Thermal Engineering Assessment:\n\n");
    for (const QString& a : th.advice) {
        adv += QStringLiteral("• ") + a + QStringLiteral("\n");
    }
    m_thAdviceLabel->setText(adv.trimmed());
}

void BacklightSimDialog::populateCircuitTab() {
    const bool isUsb = (m_design.config.powerMode == BacklightAssemblyConfig::Usb5V);
    m_kpiPowerVal->setText(QStringLiteral("%1 V · %2 mA")
        .arg(m_sim.nominalVoltageV, 0, 'f', 1)
        .arg(m_sim.nominalCurrentMa, 0, 'f', 1));
    if (m_sim.thermal.valid) {
        m_kpiThermalVal->setText(QStringLiteral("%1 mW · 最高 %2°C (%3)")
            .arg(m_sim.nominalPowerMw, 0, 'f', 0)
            .arg(m_sim.thermal.maxTempC, 0, 'f', 1)
            .arg(m_sim.thermal.hotspotRefDes));
    } else {
        m_kpiThermalVal->setText(QStringLiteral("%1 mW · ΔT +%2 °C")
            .arg(m_sim.nominalPowerMw, 0, 'f', 0)
            .arg(m_sim.estimatedTempRiseC, 0, 'f', 1));
    }

    if (isUsb) {
        m_kpiRuntimeVal->setText(AppLang::tr("USB 5V 直供（无需电池）", "USB 5V Direct Power"));
    } else if (m_sim.runtimeHoursFull > 0.0) {
        m_kpiRuntimeVal->setText(QStringLiteral("%1 h / %2 h")
            .arg(m_sim.runtimeHoursFull, 0, 'f', 1)
            .arg(m_sim.runtimeHours50Pct, 0, 'f', 1));
    } else {
        m_kpiRuntimeVal->setText(QStringLiteral("--"));
    }

    int smtCnt = 0;
    for (const auto& c : m_design.components) {
        if (c.smtAssemble) ++smtCnt;
    }
    m_kpiBomVal->setText(AppLang::tr("%1 器件 (%2 SMT) · %3 网络", "%1 parts (%2 SMT) · %3 nets")
        .arg(m_design.components.size()).arg(smtCnt).arg(m_design.nets.size()));

    if (m_sim.warnings.isEmpty()) {
        m_warnBanner->hide();
    } else {
        m_warnBanner->setText(QStringLiteral("⚠ ") + m_sim.warnings.join(QStringLiteral("\n⚠ ")));
        m_warnBanner->show();
    }

    if (m_sweepChart) {
        m_sweepChart->setData(m_sim.sweep, m_sim.nominalVoltageV, isUsb);
    }

    m_branchTable->setRowCount(m_sim.branches.size());
    for (int i = 0; i < m_sim.branches.size(); ++i) {
        const auto& br = m_sim.branches[i];
        auto setCell = [&](int col, const QString& txt, const QColor& fg = QColor()) {
            auto* it = new QTableWidgetItem(txt);
            it->setTextAlignment(Qt::AlignCenter);
            if (fg.isValid()) it->setForeground(fg);
            m_branchTable->setItem(i, col, it);
        };
        setCell(0, br.ledRefDes);
        setCell(1, br.colorName);
        setCell(2, br.resistorRefDes);
        setCell(3, QStringLiteral("%1 Ω").arg(br.resistorOhm));
        setCell(4, QString::number(br.vLed, 'f', 2));
        setCell(5, QString::number(br.iLedMa, 'f', 1));
        setCell(6, QStringLiteral("%1 / %2 mW").arg(br.resistorPowerMw, 0, 'f', 1).arg(int(br.resistorRatedMw)));
        QColor stCol(0x6C, 0xCB, 0x5F);
        if (br.status == QStringLiteral("OVERLOAD")) stCol = QColor(0xFF, 0x7A, 0x7A);
        else if (br.status == QStringLiteral("WARN")) stCol = QColor(0xF0, 0xC3, 0x6D);
        setCell(7, QStringLiteral("%1% [%2]").arg(br.resistorMarginPct, 0, 'f', 0).arg(br.status), stCol);
    }
}

void BacklightSimDialog::populateOpticalAndBomTab() {
    const auto& opt = m_sim.optical;
    if (!opt.valid || opt.heatmapImage.isNull()) {
        m_heatmapLabel->setPixmap(QPixmap());
        m_heatmapLabel->setText(AppLang::tr("尚未布灯或当前无透光区，请先布置光源。", "No LEDs or transmissive mask yet."));
        m_optUniformVal->setText(QStringLiteral("--"));
        m_optHotspotVal->setText(QStringLiteral("--"));
        m_optDarkVal->setText(QStringLiteral("--"));
        m_optAdviceLabel->setText(AppLang::tr("先点击「自动排布背光光源」即可查看光学均匀度分布。", "Place LEDs first to see optical heatmap."));
    } else {
        const QPixmap pm = QPixmap::fromImage(opt.heatmapImage).scaled(460, 270, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        m_heatmapLabel->setText(QString());
        m_heatmapLabel->setPixmap(pm);
        m_optUniformVal->setText(QStringLiteral("%1 %").arg(opt.uniformityPct, 0, 'f', 1));
        m_optHotspotVal->setText(QStringLiteral("%1 ×").arg(opt.hotspotRatio, 0, 'f', 2));
        m_optDarkVal->setText(QStringLiteral("%1 %").arg(opt.darkAreaPct, 0, 'f', 1));
        m_optAdviceLabel->setText(opt.advice.join(QStringLiteral("\n")));
    }

    struct BomRow { QString comment, footprint, lcsc; QStringList refs; };
    QVector<BomRow> rows;
    for (const auto& c : m_design.components) {
        if (c.category == QStringLiteral("Standoff") || c.category == QStringLiteral("TouchPad")) continue;
        bool found = false;
        for (auto& r : rows) {
            if (r.comment == c.value && r.footprint == c.footprint && r.lcsc == c.lcscPart) {
                r.refs.append(c.refDes);
                found = true;
                break;
            }
        }
        if (!found) rows.append({c.value, c.footprint, c.lcscPart, {c.refDes}});
    }
    m_bomTable->setRowCount(rows.size());
    for (int i = 0; i < rows.size(); ++i) {
        m_bomTable->setItem(i, 0, new QTableWidgetItem(rows[i].comment));
        m_bomTable->setItem(i, 1, new QTableWidgetItem(rows[i].refs.join(QStringLiteral(","))));
        m_bomTable->setItem(i, 2, new QTableWidgetItem(rows[i].footprint));
        m_bomTable->setItem(i, 3, new QTableWidgetItem(rows[i].lcsc.isEmpty() ? QStringLiteral("-") : rows[i].lcsc));
        auto* qItem = new QTableWidgetItem(QString::number(rows[i].refs.size()));
        qItem->setTextAlignment(Qt::AlignCenter);
        m_bomTable->setItem(i, 4, qItem);
    }

    const double bH = m_design.boardPhysicalMm.height();
    QVector<BacklightCircuit::CircuitComponent> smtList;
    for (const auto& c : m_design.components) {
        if (c.smtAssemble) smtList.append(c);
    }
    m_cplTable->setRowCount(smtList.size());
    for (int i = 0; i < smtList.size(); ++i) {
        const auto& c = smtList[i];
        m_cplTable->setItem(i, 0, new QTableWidgetItem(c.refDes));
        m_cplTable->setItem(i, 1, new QTableWidgetItem(QString::number(c.xMm, 'f', 3)));
        m_cplTable->setItem(i, 2, new QTableWidgetItem(QString::number(bH - c.yMm, 'f', 3)));
        m_cplTable->setItem(i, 3, new QTableWidgetItem(c.side));
        m_cplTable->setItem(i, 4, new QTableWidgetItem(QString::number(c.rotationDeg, 'f', 1)));
    }

    m_spiceEdit->setPlainText(BacklightCircuit::buildSpiceNetlistText(m_design, m_sim.pwmDutyPct));
}

void BacklightSimDialog::onBuildInJlcEdaClicked() {
    m_btnBuildInEda->setEnabled(false);
    m_btnSyncFromEda->setEnabled(false);
    m_edaStatusBox->show();
    m_edaProgressBar->show();
    m_edaProgressBar->setValue(4);
    m_edaStatusLabel->setText(AppLang::tr("正在检测本机嘉立创 EDA 专业版 CLI 与运行模式...",
                                          "Detecting JLCEDA Pro CLI and running mode..."));

    JlcEdaCli::detectModeAsync(this, [this](const JlcEdaCli::ModeInfo& info) {
        if (!info.cliFound || info.exePath.isEmpty()) {
            m_btnBuildInEda->setEnabled(true);
            m_btnSyncFromEda->setEnabled(true);
            m_edaStatusBox->hide();
            QMessageBox::warning(this, AppLang::tr("未检测到嘉立创 EDA 专业版", "JLCEDA Pro Not Found"),
                                 AppLang::tr("未检测到嘉立创 EDA 专业版客户端（v4.1.70+），请先安装并打开嘉立创 EDA 专业版后再试。",
                                             "JLCEDA Pro desktop client (v4.1.70+) not detected."));
            return;
        }
        if (!info.isHalfOfflineOrOffline()) {
            m_btnBuildInEda->setEnabled(true);
            m_btnSyncFromEda->setEnabled(true);
            m_edaStatusBox->hide();
            QMessageBox::information(this, AppLang::tr("需要半离线或离线模式", "Half-Offline / Offline Required"),
                                     AppLang::tr("当前嘉立创 EDA 状态为：%1。\n请打开嘉立创 EDA 专业版并切换为「半离线模式」后再点击本按钮。",
                                                 "Current JLCEDA mode: %1.\nPlease open JLCEDA Pro in HALF_OFFLINE mode and try again.")
                                         .arg(info.mode.isEmpty() ? AppLang::tr("未运行", "Not running") : info.mode));
            return;
        }

        m_jlcExePath = info.exePath;
        const QJsonObject payload = buildEdaDriverPayload(m_design, m_boardShape, m_defaultProjectName);
        JlcEdaCli::buildDriverCircuitInEdaAsync(
            info.exePath,
            payload,
            true,
            this,
            [this](int pct, const QString& msg) {
                m_edaProgressBar->setValue(qBound(0, pct, 100));
                m_edaStatusLabel->setText(msg);
            },
            [this](const JlcEdaCli::DriverEdaResult& res) {
                m_btnBuildInEda->setEnabled(true);
                m_btnSyncFromEda->setEnabled(true);
                if (res.ok) {
                    if (m_ownsEdaSession && !m_edaSessionId.isEmpty() && m_edaSessionId != res.sessionId && !m_jlcExePath.isEmpty()) {
                        JlcEdaCli::releaseSessionAsync(m_jlcExePath, m_edaSessionId, false);
                    }
                    m_edaSessionId = res.sessionId;
                    m_ownsEdaSession = !res.sessionId.isEmpty();
                    m_edaProjectName = res.projectName;
                    applyLiveEdaComponents(res.livePcbComponents, res.projectName);
                    rerunSimulation();
                    m_tabs->setCurrentIndex(0);

                    m_edaProgressBar->setValue(100);
                    m_edaStatusLabel->setText(AppLang::tr(
                        "✓ 已在嘉立创 EDA 打开工程「%1」（原理图 %2 个真实符号，PCB 已定位 %3 个封装、%4 个铜柱孔），并已同步生成 2D PCB 热仿真！",
                        "✓ Opened '%1' in JLCEDA Pro (%2 schematic symbols, %3 placed PCB footprints, %4 holes) and synced 2D PCB thermal simulation!")
                        .arg(res.projectName).arg(res.schPlacedCount).arg(res.pcbMovedCount).arg(res.standoffHolesCreated));
                } else {
                    m_edaStatusBox->hide();
                    QMessageBox::warning(this, AppLang::tr("嘉立创 EDA 构建失败", "JLCEDA Build Failed"), res.error);
                }
            });
    });
}

void BacklightSimDialog::onSyncFromJlcEdaClicked() {
    m_btnBuildInEda->setEnabled(false);
    m_btnSyncFromEda->setEnabled(false);
    m_edaStatusBox->show();
    m_edaProgressBar->show();
    m_edaProgressBar->setValue(25);
    m_edaStatusLabel->setText(AppLang::tr("正在从嘉立创 EDA 实时读取当前 PCB 器件坐标与层信息...",
                                          "Reading live PCB component coordinates from JLCEDA Pro..."));

    auto doRead = [this](const QString& exePath) {
        m_jlcExePath = exePath;
        JlcEdaCli::readLivePcbLayoutAsync(
            exePath,
            m_edaSessionId,
            m_edaProjectName,
            m_design.boardPhysicalMm.height(),
            this,
            [this](const JlcEdaCli::DriverEdaResult& res) {
                m_btnBuildInEda->setEnabled(true);
                m_btnSyncFromEda->setEnabled(true);
                if (res.ok && !res.livePcbComponents.isEmpty()) {
                    m_edaSessionId = res.sessionId;
                    applyLiveEdaComponents(res.livePcbComponents, res.projectName);
                    rerunSimulation();
                    m_tabs->setCurrentIndex(0);
                    m_edaProgressBar->setValue(100);
                    m_edaStatusLabel->setText(AppLang::tr(
                        "✓ 已从嘉立创 EDA 同步最新 PCB 布局（匹配 %1 个器件），2D PCB 热场与 CPL 已更新！",
                        "✓ Synced live PCB layout from JLCEDA Pro (%1 components matched); thermal map & CPL refreshed!")
                        .arg(m_edaSyncedCompCount));
                } else {
                    m_edaStatusBox->hide();
                    QMessageBox::information(this, AppLang::tr("未能同步嘉立创 PCB", "Sync Failed"),
                                             res.error.isEmpty()
                                                 ? AppLang::tr("当前嘉立创 PCB 中未检测到已放置器件，请先点击步骤 ① 生成并打开 PCB。",
                                                               "No placed components found in JLCEDA PCB. Please run Step 1 first.")
                                                 : res.error);
                }
            });
    };

    if (!m_jlcExePath.isEmpty()) {
        doRead(m_jlcExePath);
    } else {
        JlcEdaCli::detectModeAsync(this, [this, doRead](const JlcEdaCli::ModeInfo& info) {
            if (!info.cliFound || info.exePath.isEmpty()) {
                m_btnBuildInEda->setEnabled(true);
                m_btnSyncFromEda->setEnabled(true);
                m_edaStatusBox->hide();
                QMessageBox::warning(this, AppLang::tr("未检测到嘉立创 EDA 专业版", "JLCEDA Pro Not Found"),
                                     AppLang::tr("未检测到嘉立创 EDA 专业版客户端。", "JLCEDA Pro CLI not detected."));
                return;
            }
            doRead(info.exePath);
        });
    }
}

void BacklightSimDialog::onExportClicked() {
    const QString dir = QFileDialog::getExistingDirectory(
        this,
        AppLang::tr("选择背光驱动板资料导出目录", "Select Output Directory for Driver PCB Files"));
    if (dir.isEmpty()) return;

    const auto res = BacklightCircuit::exportStage2Package(m_design, m_sim, dir, m_defaultProjectName);
    if (!res.ok) {
        QMessageBox::warning(this, AppLang::tr("导出失败", "Export Failed"), res.error);
        return;
    }

    QString msg = AppLang::tr(
        "已成功导出背光驱动板制造与仿真资料到：\n%1\n\n"
        "• 嘉立创 SMT BOM：%2\n"
        "• 嘉立创 SMT CPL 坐标（已按当前布局）：%3\n"
        "• SPICE 仿真网表 (.cir)：%4\n"
        "• 2D PCB 温度场热力图 (.png)：%5\n"
        "• 朗伯体光学热力图 (.png)：%6\n"
        "• 完整网表与仿真报告 (.json)：%7",
        "Exported driver PCB files to:\n%1\n\n"
        "• JLCPCB SMT BOM: %2\n"
        "• JLCPCB SMT CPL: %3\n"
        "• SPICE Netlist (.cir): %4\n"
        "• 2D PCB Thermal Map (.png): %5\n"
        "• Optical Heatmap (.png): %6\n"
        "• Design & Sim Report (.json): %7")
        .arg(res.outputDir, res.bomCsvPath, res.cplCsvPath,
             res.spiceCirPath, res.thermalPngPath, res.heatmapPngPath, res.netlistJsonPath);

    QMessageBox box(QMessageBox::Information, AppLang::tr("导出完成", "Export Complete"), msg, QMessageBox::Ok, this);
    QPushButton* openBtn = box.addButton(AppLang::tr("打开输出文件夹", "Open Output Folder"), QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == openBtn) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(res.outputDir));
    }
}
