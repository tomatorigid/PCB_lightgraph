#ifndef BACKLIGHTSIMDIALOG_H
#define BACKLIGHTSIMDIALOG_H

#include "backlightcircuit.h"

#include <QDialog>
#include <QImage>
#include <QJsonArray>
#include <QString>
#include <QVector>

class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QTableWidget;
class QTabWidget;
class VoltageSweepChartWidget;

class BacklightSimDialog : public QDialog
{
    Q_OBJECT
public:
    explicit BacklightSimDialog(
        const BacklightCircuit::CircuitDesign& design,
        const QImage& bottomMask,
        const QImage& copperMask,
        const BoardShapeConfig& boardShape,
        const QVector<LEDStrip>& leds,
        const QString& defaultProjectName = QStringLiteral("Backlight_Driver"),
        QWidget* parent = nullptr);
    ~BacklightSimDialog() override;

    const BacklightCircuit::SimulationResult& simulationResult() const { return m_sim; }
    void setInitialEdaSync(const QString& exePath,
                           const QString& sessionId,
                           const QString& projectName,
                           const QJsonArray& liveComps);

private:
    void buildUi();
    void applyLiveEdaComponents(const QJsonArray& liveComps, const QString& projName);
    void rerunSimulation();
    void populateThermalTab();
    void populateCircuitTab();
    void populateOpticalAndBomTab();
    void onBuildInJlcEdaClicked();
    void onSyncFromJlcEdaClicked();
    void onExportClicked();

    BacklightCircuit::CircuitDesign m_design;
    BacklightCircuit::SimulationResult m_sim;
    QImage m_bottomMask;
    QImage m_copperMask;
    BoardShapeConfig m_boardShape;
    QVector<LEDStrip> m_leds;
    QString m_defaultProjectName;

    // 嘉立创 EDA 实时联调状态
    QString m_jlcExePath;
    QString m_edaSessionId;
    QString m_edaProjectName;
    bool m_ownsEdaSession = false;
    bool m_syncedFromEda = false;
    bool m_allowOfflineEstimate = false;
    int m_edaSyncedCompCount = 0;

    // 顶部工作流与参数栏
    QPushButton* m_btnBuildInEda = nullptr;
    QPushButton* m_btnSyncFromEda = nullptr;
    QSlider* m_pwmSlider = nullptr;
    QLabel* m_pwmValLabel = nullptr;
    QSpinBox* m_batCapSpin = nullptr;
    QCheckBox* m_chkChargingHeat = nullptr;
    QPushButton* m_btnExport = nullptr;

    // 嘉立创状态/进度条
    QWidget* m_edaStatusBox = nullptr;
    QLabel* m_edaStatusLabel = nullptr;
    QProgressBar* m_edaProgressBar = nullptr;

    QTabWidget* m_tabs = nullptr;

    // Tab 1: 2D PCB 空间热仿真（先在嘉立创放好真实 PCB，再同步仿真；支持离线预估兜底）
    QStackedWidget* m_thermalStack = nullptr;
    QLabel* m_thermalSourceBadge = nullptr;
    QLabel* m_thermalMapLabel = nullptr;
    QLabel* m_thermalLegendBar = nullptr;
    QLabel* m_thAmbientVal = nullptr;
    QLabel* m_thMaxVal = nullptr;
    QLabel* m_thAvgVal = nullptr;
    QLabel* m_thHotspotVal = nullptr;
    QLabel* m_thAdviceLabel = nullptr;

    // Tab 2: 电路曲线与支路核算
    QLabel* m_kpiPowerVal = nullptr;
    QLabel* m_kpiThermalVal = nullptr;
    QLabel* m_kpiRuntimeVal = nullptr;
    QLabel* m_kpiBomVal = nullptr;
    QLabel* m_warnBanner = nullptr;
    VoltageSweepChartWidget* m_sweepChart = nullptr;
    QTableWidget* m_branchTable = nullptr;

    // Tab 3: 光学均匀度热力图与 BOM / CPL / SPICE
    QLabel* m_heatmapLabel = nullptr;
    QLabel* m_optUniformVal = nullptr;
    QLabel* m_optHotspotVal = nullptr;
    QLabel* m_optDarkVal = nullptr;
    QLabel* m_optAdviceLabel = nullptr;
    QTableWidget* m_bomTable = nullptr;
    QTableWidget* m_cplTable = nullptr;
    QPlainTextEdit* m_spiceEdit = nullptr;
};

#endif // BACKLIGHTSIMDIALOG_H
