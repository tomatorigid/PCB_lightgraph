#ifndef BACKLIGHTSIMDIALOG_H
#define BACKLIGHTSIMDIALOG_H

#include "backlightcircuit.h"

#include <QDialog>
#include <QImage>
#include <QString>
#include <QVector>

class QLabel;
class QPlainTextEdit;
class QPushButton;
class QSlider;
class QSpinBox;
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

    const BacklightCircuit::SimulationResult& simulationResult() const { return m_sim; }

private:
    void buildUi();
    void rerunSimulation();
    void populateCircuitTab();
    void populateOpticalTab();
    void populateSchematicAndBomTab();
    void updateSchematicPixmap();
    void onExportClicked();

    BacklightCircuit::CircuitDesign m_design;
    BacklightCircuit::SimulationResult m_sim;
    QImage m_bottomMask;
    QImage m_copperMask;
    BoardShapeConfig m_boardShape;
    QVector<LEDStrip> m_leds;
    QString m_defaultProjectName;

    // 顶部交互参数栏
    QSlider* m_pwmSlider = nullptr;
    QLabel* m_pwmValLabel = nullptr;
    QSpinBox* m_batCapSpin = nullptr;
    QPushButton* m_btnExport = nullptr;

    QTabWidget* m_tabs = nullptr;

    // Tab 1: 电路与热仿真
    QLabel* m_kpiPowerVal = nullptr;
    QLabel* m_kpiThermalVal = nullptr;
    QLabel* m_kpiRuntimeVal = nullptr;
    QLabel* m_kpiBomVal = nullptr;
    QLabel* m_warnBanner = nullptr;
    VoltageSweepChartWidget* m_sweepChart = nullptr;
    QTableWidget* m_branchTable = nullptr;

    // Tab 2: 光学均匀度热力图
    QLabel* m_heatmapLabel = nullptr;
    QLabel* m_optUniformVal = nullptr;
    QLabel* m_optHotspotVal = nullptr;
    QLabel* m_optMinMeanVal = nullptr;
    QLabel* m_optDarkVal = nullptr;
    QLabel* m_optAdviceLabel = nullptr;

    // Tab 3: 原理图、BOM、CPL、SPICE
    QLabel* m_svgPreviewLabel = nullptr;
    QPushButton* m_btnSvgZoom = nullptr;
    bool m_svgFullScale = false;
    QString m_currentSvgText;
    QTableWidget* m_bomTable = nullptr;
    QTableWidget* m_cplTable = nullptr;
    QPlainTextEdit* m_spiceEdit = nullptr;
};

#endif // BACKLIGHTSIMDIALOG_H
