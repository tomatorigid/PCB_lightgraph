#ifndef TUTORIALGUIDE_H
#define TUTORIALGUIDE_H

#include <QObject>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QVector>
#include <QWidget>
#include <functional>

class QLabel;
class QMainWindow;
class QPushButton;
class QProgressBar;
class QScrollArea;
class QTimer;
class QGroupBox;
class QFrame;

/**
 * @brief 交互式新手调参引导步骤描述（支持中英文动态切换、实时状态反馈与快捷动作）
 */
struct TutorialStep {
    enum class DockHint {
        Center,         // 居中显示（如欢迎页）
        PreviewBottom,  // 停靠在左侧预览区下方，不遮挡右侧参数栏与顶部预览栏
        PreviewTop      // 停靠在左侧预览区偏上位置
    };

    struct LiveStatus {
        enum class Tone { None, Info, Success, Warning };
        Tone tone = Tone::None;
        QString text;
    };

    struct QuickAction {
        bool visible = false;
        bool enabled = true;
        QString label;
        std::function<void()> onTriggered;
        bool accent = false;
    };

    struct CheckItem {
        QString label;
        bool done = false;
        bool optional = false; // true 时仅展示状态，不阻塞「下一步」
    };

    QString id;
    bool isNewFeature = false;
    bool isOptionalStep = false;
    DockHint dock = DockHint::PreviewBottom;
    bool keepPreviewBright = true; // 高亮右侧参数时，同步保持左侧预览区清晰可见

    std::function<QString()> badgeText;
    std::function<QString()> titleText;
    std::function<QString()> menuTitleText;
    std::function<QString()> bodyHtml;
    std::function<QString()> tipHtml;
    std::function<QString()> nextButtonText;

    // 高亮目标控件（多个控件时取并集包络框；首个可见控件用于自动滚动定位）
    std::function<QVector<QWidget*>()> targetWidgets;
    // 安全自动展开的非开关型分组（仅用于折叠不改变处理效果的分组，如基础参数/板框外形/图纸操作）
    std::function<QGroupBox*()> safeAutoExpandGroup;
    std::function<QVector<CheckItem>()> checkItems;
    std::function<LiveStatus()> liveStatus;
    std::function<QuickAction()> quickAction;
};

class TutorialHighlightOverlay;
class TutorialGuideCard;

/**
 * @brief 非模态交互式 GUI 调参引导控制器
 *
 * 特点：
 * - 鼠标完全穿透高亮遮罩，用户可在阅读步骤的同时直接拖滑杆、切换 2D/3D、导入导出；
 * - 高亮右侧参数区时，同步保留左侧预览区不压暗，方便边调边看效果；
 * - 支持目录跳步、折叠成小条、自由拖动、实时语言切换与高分屏缩放自适应。
 */
class TutorialGuideController : public QObject {
    Q_OBJECT
public:
    explicit TutorialGuideController(QMainWindow* mainWindow,
                                     QWidget* previewPanel,
                                     QScrollArea* controlScroll,
                                     QObject* parent = nullptr);
    ~TutorialGuideController() override;

    void setSteps(QVector<TutorialStep> steps);
    void setExpandGroupCallback(std::function<void(QGroupBox*)> cb);

    void start(int stepIndex = 0, bool markCompletedOnDismiss = true);
    void finish(bool markCompleted = true);
    void goToStep(int index);
    void nextStep();
    void prevStep();
    void toggleCollapsed();
    void refreshTexts();
    void refreshGeometryAndStatus();

    double cardScale() const { return m_cardScale; }
    void setCardScale(double scale, bool persist = true);
    static double savedCardScale();
    static QString cardScaleSettingsKey();

    bool isActive() const { return m_active; }
    int currentStepIndex() const { return m_currentStep; }
    int stepCount() const { return m_steps.size(); }
    QString currentStepId() const;
    bool canAdvanceCurrentStep() const;
    QVector<TutorialStep::CheckItem> currentStepChecks() const;

    static bool isFirstRunCompleted();
    static void setFirstRunCompleted(bool completed);
    static QString settingsKey();

signals:
    void started();
    void closed(bool completed);
    void stepChanged(int index, const QString& stepId);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void applyCurrentStep(bool resetCardPos);
    void updateOverlayGeometry();
    void positionCard(bool forceAutoPosition);
    void clampCardToBounds();
    void scrollControlToTargets(const QVector<QWidget*>& targets);
    QRect computeTargetHighlightRect(bool& hasTarget, bool& isInsideScroll) const;
    QRect computePreviewBrightRect() const;

    QPointer<QMainWindow> m_mainWindow;
    QPointer<QWidget> m_previewPanel;
    QPointer<QScrollArea> m_controlScroll;
    QPointer<TutorialHighlightOverlay> m_overlay;
    QPointer<TutorialGuideCard> m_card;
    QTimer* m_syncTimer = nullptr;

    QVector<TutorialStep> m_steps;
    std::function<void(QGroupBox*)> m_expandGroupCb;

    bool m_active = false;
    bool m_markCompletedOnDismiss = true;
    bool m_userDraggedCard = false;
    bool m_collapsed = false;
    bool m_inLayoutSync = false;
    int m_currentStep = 0;
    qreal m_pulsePhase = 0.0;
    double m_cardScale = 1.0;
};

#endif // TUTORIALGUIDE_H
