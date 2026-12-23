#include "backlightsimdialog.h"
#include "applang.h"

#include <QAbstractItemView>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QSvgRenderer>
#endif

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

        // 标题与图例（顶部独立一行，避免与坐标轴单位重叠）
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

        // 水平网格 + 左右坐标刻度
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

        // X 轴网格 + 刻度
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

        // 坐标轴标签（置于刻度栏上方，不与顶部标题行冲突）
        p.setPen(QColor(0x9E, 0xCB, 0xFF));
        p.drawText(QRectF(full.left() + 4, plot.top() - 18, 54, 15), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("mA"));
        p.setPen(QColor(0xB8, 0xE6, 0xB2));
        p.drawText(QRectF(plot.right() + 6, plot.top() - 18, 54, 15), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Rel %"));

        // 标称工作电压竖线
        if (m_nominalV >= vMin && m_nominalV <= vMax) {
            const double nx = xForV(m_nominalV);
            p.setPen(QPen(QColor(0x9A, 0x9A, 0x9A, 180), 1.2, Qt::DashLine));
            p.drawLine(QPointF(nx, plot.top()), QPointF(nx, plot.bottom()));
            p.setPen(QColor(0xF3, 0xF3, 0xF3));
            p.drawText(QRectF(nx - 42, plot.top() + 2, 84, 16), Qt::AlignCenter,
                       QStringLiteral("Nom %1V").arg(m_nominalV, 0, 'f', 1));
        }

        // 电流面积填充 + 曲线
        QPainterPath iPath;
        QPainterPath iFill;
        QPainterPath bMaxPath;
        QPainterPath bMinPath;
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
    setWindowTitle(AppLang::tr("背光驱动电路仿真、光学热力图与 BOM/原理图导出",
                               "Backlight Driver Simulation, Optical Heatmap & BOM/Schematic Export"));
    resize(1040, 740);
    setMinimumSize(860, 620);

    buildUi();
    rerunSimulation();
}

void BacklightSimDialog::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 12);
    root->setSpacing(10);

    // 顶部交互控制条（原生 Fluent 中性深灰卡片，限定 #id 选择器避免覆盖子控件 FluentUI3Style）
    auto* topBar = new QFrame(this);
    topBar->setObjectName(QStringLiteral("simTopControlBar"));
    topBar->setStyleSheet(QStringLiteral(
        "QFrame#simTopControlBar { background-color: #232323; border: 1px solid #3D3D3D; border-radius: 8px; }"));
    auto* topLay = new QHBoxLayout(topBar);
    topLay->setContentsMargins(12, 8, 12, 8);
    topLay->setSpacing(12);

    auto* pwmLbl = new QLabel(AppLang::tr("PWM 调光占空比:", "PWM Duty:"), topBar);
    pwmLbl->setStyleSheet(QStringLiteral("QLabel { color: #DCDCDC; background: transparent; }"));
    m_pwmSlider = new QSlider(Qt::Horizontal, topBar);
    m_pwmSlider->setObjectName(QStringLiteral("simPwmDutySlider"));
    m_pwmSlider->setRange(5, 100);
    m_pwmSlider->setValue(100);
    m_pwmSlider->setFixedWidth(150);
    m_pwmValLabel = new QLabel(QStringLiteral("100%"), topBar);
    m_pwmValLabel->setFixedWidth(42);
    m_pwmValLabel->setStyleSheet(QStringLiteral("QLabel { color: #60CDFF; font-weight: bold; background: transparent; }"));

    auto* batLbl = new QLabel(AppLang::tr("电池容量 (mAh):", "Battery (mAh):"), topBar);
    batLbl->setStyleSheet(QStringLiteral("QLabel { color: #DCDCDC; background: transparent; }"));
    m_batCapSpin = new QSpinBox(topBar);
    m_batCapSpin->setObjectName(QStringLiteral("simBatteryMahSpin"));
    m_batCapSpin->setRange(100, 10000);
    m_batCapSpin->setSingleStep(100);
    m_batCapSpin->setValue(1000);
    m_batCapSpin->setFixedWidth(88);

    m_btnExport = new QPushButton(
        AppLang::tr("一键导出全套资料 (BOM / CPL / SPICE / SVG / .esch2)...",
                    "Export Full Package (BOM / CPL / SPICE / SVG / .esch2)..."),
        topBar);
    m_btnExport->setObjectName(QStringLiteral("btnExportStage2"));
    m_btnExport->setProperty("accent", true);

    topLay->addWidget(pwmLbl);
    topLay->addWidget(m_pwmSlider);
    topLay->addWidget(m_pwmValLabel);
    topLay->addSpacing(8);
    topLay->addWidget(batLbl);
    topLay->addWidget(m_batCapSpin);
    topLay->addStretch();
    topLay->addWidget(m_btnExport);
    root->addWidget(topBar);

    connect(m_pwmSlider, &QSlider::valueChanged, this, [this](int v) {
        m_pwmValLabel->setText(QStringLiteral("%1%").arg(v));
        rerunSimulation();
    });
    connect(m_batCapSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        rerunSimulation();
    });
    connect(m_btnExport, &QPushButton::clicked, this, &BacklightSimDialog::onExportClicked);

    // 主 Tab 区域
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("tabBacklightSim"));
    root->addWidget(m_tabs, 1);

    // ================= Tab 1: 电路与热仿真 =================
    auto* tab1 = new QWidget(m_tabs);
    auto* t1Lay = new QVBoxLayout(tab1);
    t1Lay->setContentsMargins(10, 10, 10, 10);
    t1Lay->setSpacing(10);

    auto* kpiRow = new QHBoxLayout;
    kpiRow->setSpacing(10);
    kpiRow->addWidget(makeKpiCard(AppLang::tr("标称供电与总电流", "Nominal Supply & Current"), m_kpiPowerVal, tab1));
    kpiRow->addWidget(makeKpiCard(AppLang::tr("整板功耗与估算温升", "Total Power & Temp Rise"), m_kpiThermalVal, tab1));
    kpiRow->addWidget(makeKpiCard(AppLang::tr("续航估算 (满亮 / 50%)", "Est. Runtime (100% / 50%)"), m_kpiRuntimeVal, tab1));
    kpiRow->addWidget(makeKpiCard(AppLang::tr("器件与网络统计", "Components & Nets"), m_kpiBomVal, tab1));
    t1Lay->addLayout(kpiRow);

    m_warnBanner = new QLabel(tab1);
    m_warnBanner->setWordWrap(true);
    m_warnBanner->setStyleSheet(QStringLiteral(
        "QLabel { color: #F0C36D; background-color: #2B2418; border: 1px solid #6B5227; border-radius: 6px; padding: 7px 10px; font-size: 12px; }"));
    m_warnBanner->hide();
    t1Lay->addWidget(m_warnBanner);

    m_sweepChart = new VoltageSweepChartWidget(tab1);
    t1Lay->addWidget(m_sweepChart);

    m_branchTable = new QTableWidget(tab1);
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

    m_tabs->addTab(tab1, AppLang::tr("1. 电路与热仿真", "1. Circuit & Thermal Sim"));

    // ================= Tab 2: 光学均匀度热力图 =================
    auto* tab2 = new QWidget(m_tabs);
    auto* t2Lay = new QHBoxLayout(tab2);
    t2Lay->setContentsMargins(10, 10, 10, 10);
    t2Lay->setSpacing(12);

    auto* leftHeat = new QVBoxLayout;
    leftHeat->setSpacing(8);
    m_heatmapLabel = new QLabel(tab2);
    m_heatmapLabel->setAlignment(Qt::AlignCenter);
    m_heatmapLabel->setMinimumSize(460, 420);
    m_heatmapLabel->setStyleSheet(QStringLiteral(
        "QLabel { background-color: #1E1E1E; border: 1px solid #3D3D3D; border-radius: 8px; color: #A0A0A0; }"));
    leftHeat->addWidget(m_heatmapLabel, 1);

    auto* legendBar = new QLabel(tab2);
    legendBar->setAlignment(Qt::AlignCenter);
    legendBar->setFixedHeight(26);
    legendBar->setStyleSheet(QStringLiteral(
        "QLabel { color: #FFFFFF; font-size: 11px; font-weight: bold; border-radius: 6px; border: 1px solid #3D3D3D; "
        "background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1a237e, stop:0.28 #0284c7, stop:0.55 #15803d, stop:0.78 #b45309, stop:1 #b91c1c); }"));
    legendBar->setText(AppLang::tr("照度热力图：暗区 (0%) ◀━━━━━━━━ 朗伯体物理透光照度 ━━━━━━━━▶ 峰值亮斑 (100%)   |   ○ LED / — 灯丝",
                                   "Irradiance: Dark (0%) ◀━━━━━━━━ Lambertian Transmitted Flux ━━━━━━━━▶ Peak (100%)   |   ○ LED / — Filament"));
    leftHeat->addWidget(legendBar);
    t2Lay->addLayout(leftHeat, 3);

    auto* rightOpt = new QVBoxLayout;
    rightOpt->setSpacing(10);
    rightOpt->addWidget(makeKpiCard(AppLang::tr("透光区照度均匀度 (1 - CV)", "Optical Uniformity (1 - CV)"), m_optUniformVal, tab2));
    rightOpt->addWidget(makeKpiCard(AppLang::tr("峰值 / 均值亮斑比", "Hotspot Peak / Mean Ratio"), m_optHotspotVal, tab2));
    rightOpt->addWidget(makeKpiCard(AppLang::tr("最暗点 / 均值比", "Min / Mean Ratio"), m_optMinMeanVal, tab2));
    rightOpt->addWidget(makeKpiCard(AppLang::tr("低照度暗区占比 (<25% 峰值)", "Dark Area (<25% Peak)"), m_optDarkVal, tab2));

    m_optAdviceLabel = new QLabel(tab2);
    m_optAdviceLabel->setWordWrap(true);
    m_optAdviceLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_optAdviceLabel->setStyleSheet(QStringLiteral(
        "QLabel { color: #DCDCDC; background-color: #232323; border: 1px solid #3D3D3D; border-radius: 8px; padding: 10px 12px; font-size: 12px; }"));
    rightOpt->addWidget(m_optAdviceLabel, 1);
    t2Lay->addLayout(rightOpt, 2);

    m_tabs->addTab(tab2, AppLang::tr("2. 光学均匀度热力图", "2. Optical Heatmap"));

    // ================= Tab 3: 原理图、BOM / CPL 与 SPICE =================
    auto* tab3 = new QWidget(m_tabs);
    auto* t3Lay = new QVBoxLayout(tab3);
    t3Lay->setContentsMargins(10, 10, 10, 10);
    t3Lay->setSpacing(8);

    auto* splitter = new QSplitter(Qt::Vertical, tab3);

    auto* svgPanel = new QWidget(splitter);
    auto* svgPanelLay = new QVBoxLayout(svgPanel);
    svgPanelLay->setContentsMargins(0, 0, 0, 0);
    svgPanelLay->setSpacing(6);

    auto* svgHeader = new QHBoxLayout;
    auto* svgTitle = new QLabel(
        AppLang::tr("自动生成驱动原理图预览（支持导出嘉立创专业版 .esch2 与矢量 .svg）",
                    "Auto-Generated Schematic Preview (Exports JLCEDA Pro .esch2 & Vector .svg)"),
        svgPanel);
    svgTitle->setStyleSheet(QStringLiteral("QLabel { color: #F3F3F3; font-weight: bold; }"));
    m_btnSvgZoom = new QPushButton(AppLang::tr("切换 100% 原寸", "Toggle 100% Scale"), svgPanel);
    connect(m_btnSvgZoom, &QPushButton::clicked, this, [this]() {
        m_svgFullScale = !m_svgFullScale;
        m_btnSvgZoom->setText(m_svgFullScale
            ? AppLang::tr("适应窗口宽度", "Fit Width")
            : AppLang::tr("切换 100% 原寸", "Toggle 100% Scale"));
        updateSchematicPixmap();
    });
    svgHeader->addWidget(svgTitle);
    svgHeader->addStretch();
    svgHeader->addWidget(m_btnSvgZoom);
    svgPanelLay->addLayout(svgHeader);

    auto* svgScroll = new QScrollArea(svgPanel);
    svgScroll->setObjectName(QStringLiteral("simSvgScroll"));
    svgScroll->setWidgetResizable(true);
    svgScroll->setStyleSheet(QStringLiteral("QScrollArea#simSvgScroll { background-color: #1E1E1E; border: 1px solid #3D3D3D; border-radius: 8px; }"));
    m_svgPreviewLabel = new QLabel(svgScroll);
    m_svgPreviewLabel->setAlignment(Qt::AlignCenter);
    m_svgPreviewLabel->setStyleSheet(QStringLiteral("QLabel { background-color: #1E1E1E; padding: 6px; }"));
    svgScroll->setWidget(m_svgPreviewLabel);
    svgPanelLay->addWidget(svgScroll, 1);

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

    splitter->addWidget(svgPanel);
    splitter->addWidget(dataTabs);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    splitter->setSizes({360, 220});
    t3Lay->addWidget(splitter, 1);

    m_tabs->addTab(tab3, AppLang::tr("3. 原理图、BOM 与导出", "3. Schematic, BOM & Export"));

    // 底部关闭按钮行
    auto* botLay = new QHBoxLayout;
    auto* noteLbl = new QLabel(
        AppLang::tr("注：本仿真在本地毫秒级完成非线性 LED I-V + 朗伯体光学求解；导出的 .esch2 符合嘉立创 EDA 专业版格式规范，.cir 可导入 ngspice/LTspice。",
                    "Note: Local real-time non-linear LED I-V + Lambertian optical solver; exported .esch2 follows JLCEDA Pro format and .cir runs in ngspice/LTspice."),
        this);
    noteLbl->setStyleSheet(QStringLiteral("QLabel { color: #9A9A9A; font-size: 12px; }"));
    auto* btnClose = new QPushButton(AppLang::tr("关闭", "Close"), this);
    connect(btnClose, &QPushButton::clicked, this, &QDialog::accept);
    botLay->addWidget(noteLbl, 1);
    botLay->addWidget(btnClose);
    root->addLayout(botLay);
}

void BacklightSimDialog::rerunSimulation() {
    const double duty = m_pwmSlider ? double(m_pwmSlider->value()) : 100.0;
    const int batMah = m_batCapSpin ? m_batCapSpin->value() : 1000;
    m_sim = BacklightCircuit::runSimulation(
        m_design, m_bottomMask, m_copperMask, m_boardShape, m_leds, duty, batMah);

    populateCircuitTab();
    populateOpticalTab();
    populateSchematicAndBomTab();
}

void BacklightSimDialog::populateCircuitTab() {
    const bool isUsb = (m_design.config.powerMode == BacklightAssemblyConfig::Usb5V);
    m_kpiPowerVal->setText(QStringLiteral("%1 V · %2 mA")
        .arg(m_sim.nominalVoltageV, 0, 'f', 1)
        .arg(m_sim.nominalCurrentMa, 0, 'f', 1));
    m_kpiThermalVal->setText(QStringLiteral("%1 mW · ΔT +%2 °C")
        .arg(m_sim.nominalPowerMw, 0, 'f', 0)
        .arg(m_sim.estimatedTempRiseC, 0, 'f', 1));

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

void BacklightSimDialog::populateOpticalTab() {
    const auto& opt = m_sim.optical;
    if (!opt.valid || opt.heatmapImage.isNull()) {
        m_heatmapLabel->setPixmap(QPixmap());
        m_heatmapLabel->setText(AppLang::tr("尚未布灯或当前无透光区，请先布置光源并确认透光阈值。",
                                            "No LEDs or transmissive mask available yet."));
        m_optUniformVal->setText(QStringLiteral("--"));
        m_optHotspotVal->setText(QStringLiteral("--"));
        m_optMinMeanVal->setText(QStringLiteral("--"));
        m_optDarkVal->setText(QStringLiteral("--"));
        m_optAdviceLabel->setText(AppLang::tr("提示：先在主界面点击「按硬件规格自动排布光源」，再打开本仿真窗口即可看到真实铜柱间距下的透光均匀度分布。",
                                              "Tip: Click Auto-Place LEDs first to see the optical irradiance heatmap for your standoff height."));
        return;
    }

    const QPixmap pm = QPixmap::fromImage(opt.heatmapImage).scaled(
        520, 440, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    m_heatmapLabel->setText(QString());
    m_heatmapLabel->setPixmap(pm);

    m_optUniformVal->setText(QStringLiteral("%1 %").arg(opt.uniformityPct, 0, 'f', 1));
    m_optHotspotVal->setText(QStringLiteral("%1 ×").arg(opt.hotspotRatio, 0, 'f', 2));
    m_optMinMeanVal->setText(QStringLiteral("%1 %").arg(opt.minToMeanPct, 0, 'f', 1));
    m_optDarkVal->setText(QStringLiteral("%1 %").arg(opt.darkAreaPct, 0, 'f', 1));

    QString advText = AppLang::tr("光学评估建议（当前铜柱高度 %1 mm）：\n\n",
                                  "Optical Assessment (Standoff Height %1 mm):\n\n")
        .arg(m_design.config.standoffHeightMm, 0, 'f', 1);
    for (const QString& a : opt.advice) {
        advText += QStringLiteral("• ") + a + QStringLiteral("\n");
    }
    m_optAdviceLabel->setText(advText.trimmed());
}

void BacklightSimDialog::populateSchematicAndBomTab() {
    m_currentSvgText = BacklightCircuit::buildSchematicSvgText(m_design, m_sim);
    updateSchematicPixmap();

    // BOM 分组汇总
    struct BomRow {
        QString comment;
        QString footprint;
        QString lcsc;
        QStringList refs;
    };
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

    // CPL 贴片坐标表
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

void BacklightSimDialog::updateSchematicPixmap() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QSvgRenderer renderer(m_currentSvgText.toUtf8());
    if (!renderer.isValid()) {
        m_svgPreviewLabel->setText(AppLang::tr("SVG 原理图渲染失败", "SVG schematic render failed"));
        return;
    }
    QSize sz = renderer.defaultSize();
    if (!sz.isValid() || sz.isEmpty()) sz = QSize(1040, 560);
    if (!m_svgFullScale && sz.width() > 920) {
        const double s = 920.0 / double(sz.width());
        sz = QSize(920, qMax(260, int(std::round(sz.height() * s))));
    }
    QImage img(sz, QImage::Format_ARGB32_Premultiplied);
    img.fill(QColor(0x1E, 0x1E, 0x1E));
    QPainter p(&img);
    renderer.render(&p);
    p.end();
    m_svgPreviewLabel->setPixmap(QPixmap::fromImage(img));
#else
    m_svgPreviewLabel->setText(AppLang::tr("当前 Qt5 编译环境不含 SVG 预览，请直接导出后用浏览器查看 .svg。",
                                           "SVG preview requires Qt6; please export and open the .svg file."));
#endif
}

void BacklightSimDialog::onExportClicked() {
    const QString dir = QFileDialog::getExistingDirectory(
        this,
        AppLang::tr("选择背光驱动电路资料导出目录", "Select Output Directory for Driver PCB Package"));
    if (dir.isEmpty()) return;

    const auto res = BacklightCircuit::exportStage2Package(m_design, m_sim, dir, m_defaultProjectName);
    if (!res.ok) {
        QMessageBox::warning(this, AppLang::tr("导出失败", "Export Failed"), res.error);
        return;
    }

    QString msg = AppLang::tr(
        "已成功导出阶段 2 完整电路与仿真资料到：\n%1\n\n"
        "• 嘉立创 SMT BOM：%2\n"
        "• 嘉立创 SMT CPL 坐标：%3\n"
        "• 嘉立创专业版原理图 (.esch2)：%4\n"
        "• 矢量原理图 (.svg)：%5\n"
        "• SPICE 仿真网表 (.cir)：%6\n"
        "• 完整网表与仿真报告 (.json)：%7",
        "Exported Stage 2 driver package to:\n%1\n\n"
        "• JLCPCB SMT BOM: %2\n"
        "• JLCPCB SMT CPL: %3\n"
        "• JLCEDA Pro Schematic (.esch2): %4\n"
        "• Vector Schematic (.svg): %5\n"
        "• SPICE Netlist (.cir): %6\n"
        "• Design & Sim Report (.json): %7")
        .arg(res.outputDir, res.bomCsvPath, res.cplCsvPath, res.schematicEsch2Path,
             res.schematicSvgPath, res.spiceCirPath, res.netlistJsonPath);
    if (!res.heatmapPngPath.isEmpty()) {
        msg += AppLang::tr("\n• 朗伯体光学热力图 (.png)：%1", "\n• Optical Heatmap (.png): %1").arg(res.heatmapPngPath);
    }

    QMessageBox box(QMessageBox::Information, AppLang::tr("导出完成", "Export Complete"), msg, QMessageBox::Ok, this);
    QPushButton* openBtn = box.addButton(AppLang::tr("打开输出文件夹", "Open Output Folder"), QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == openBtn) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(res.outputDir));
    }
}
