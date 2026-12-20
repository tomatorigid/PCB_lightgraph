#include "tutorialguide.h"
#include "applang.h"

#include <QApplication>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>

namespace {
constexpr int kCardShadowMargin = 10;

QPoint mouseGlobalPos(const QMouseEvent* event) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return event->globalPosition().toPoint();
#else
    return event->globalPos();
#endif
}

QPoint mouseLocalPos(const QMouseEvent* event) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return event->position().toPoint();
#else
    return event->pos();
#endif
}

QPoint mapTopLeftToOverlay(const QWidget* from, const QMainWindow* win, const QWidget* overlay) {
    if (!from || !overlay) return QPoint();
    if (win && win->isAncestorOf(from)) {
        return from->mapTo(win, QPoint(0, 0)) - overlay->pos();
    }
    return overlay->mapFromGlobal(from->mapToGlobal(QPoint(0, 0)));
}
} // namespace

// ============================================================================
// TutorialHighlightOverlay: 鼠标完全穿透的高亮聚光灯层
// ============================================================================
class TutorialHighlightOverlay : public QWidget {
public:
    explicit TutorialHighlightOverlay(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setFocusPolicy(Qt::NoFocus);
        hide();
    }

    void setSpotlight(const QRect& targetRect,
                      const QRect& previewBrightRect,
                      bool hasTarget,
                      bool isNewStep,
                      qreal pulsePhase,
                      const QString& calloutText)
    {
        const bool geomChanged = (m_targetRect != targetRect)
            || (m_previewBrightRect != previewBrightRect)
            || (m_hasTarget != hasTarget)
            || (m_isNewStep != isNewStep)
            || (m_calloutText != calloutText);
        m_targetRect = targetRect;
        m_previewBrightRect = previewBrightRect;
        m_hasTarget = hasTarget;
        m_isNewStep = isNewStep;
        m_pulsePhase = pulsePhase;
        m_calloutText = calloutText;
        if (geomChanged || m_hasTarget) {
            update();
        }
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRect full = rect();
        if (!full.isValid()) return;

        // 1. 半透明压暗背景，依次抠出“目标控件”与“预览区”（逐次 subtracted，避免重叠区 OddEvenFill 异或抵消）
        QPainterPath scrimPath;
        scrimPath.addRect(QRectF(full));

        if (m_hasTarget && m_targetRect.isValid() && !m_targetRect.isEmpty()) {
            QPainterPath targetHole;
            targetHole.addRoundedRect(QRectF(m_targetRect), 10.0, 10.0);
            scrimPath = scrimPath.subtracted(targetHole);
        }
        if (m_previewBrightRect.isValid() && !m_previewBrightRect.isEmpty()) {
            QPainterPath previewHole;
            previewHole.addRoundedRect(QRectF(m_previewBrightRect), 10.0, 10.0);
            scrimPath = scrimPath.subtracted(previewHole);
        }

        const int scrimAlpha = m_hasTarget ? 115 : 132;
        p.fillPath(scrimPath, QColor(0, 0, 0, scrimAlpha));

        // 预览区保持极淡中性边框（目标位于预览区内部时不叠画外框，避免双框干扰）
        if (m_previewBrightRect.isValid() && !m_previewBrightRect.isEmpty()
            && !(m_hasTarget && m_previewBrightRect.contains(m_targetRect))) {
            p.setPen(QPen(QColor(255, 255, 255, 28), 1.0));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(m_previewBrightRect).adjusted(0.5, 0.5, -0.5, -0.5), 8.0, 8.0);
        }

        // 2. 目标高亮边框：使用与 FluentUI3Style 一致的克制 WinUI3 强调色，无霓虹光晕
        if (m_hasTarget && m_targetRect.isValid() && !m_targetRect.isEmpty()) {
            const qreal wave = 0.5 + 0.5 * std::sin(m_pulsePhase);
            QColor accent = palette().color(QPalette::Active, QPalette::Highlight);
            if (!accent.isValid() || accent.saturation() < 20) {
                accent = QColor(76, 160, 224); // FluentColorScheme Dark Accent
            }
            if (m_isNewStep) {
                accent = QColor(198, 168, 92); // 克制的暖沉金色，与软件沉金主题呼应
            }

            // 单层柔和外描边
            QColor softHalo = accent;
            softHalo.setAlpha(qRound(32 + 24 * wave));
            p.setPen(QPen(softHalo, 4.0));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(m_targetRect).adjusted(-1.5, -1.5, 1.5, 1.5), 9.0, 9.0);

            // 主高亮边框
            QColor border = accent;
            border.setAlpha(qRound(205 + 40 * wave));
            p.setPen(QPen(border, 1.8));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(m_targetRect).adjusted(0.5, 0.5, -0.5, -0.5), 8.0, 8.0);

            // 目标角标：WinUI3 深灰浮层底 + 细强调边框（与原生 ToolTip 风格统一）
            if (!m_calloutText.isEmpty()) {
                QFont tagFont = font();
                tagFont.setPixelSize(qMax(11, tagFont.pixelSize() > 0 ? tagFont.pixelSize() - 1 : 11));
                p.setFont(tagFont);
                const QFontMetrics fm(tagFont);
                const QSize textSz = fm.size(Qt::TextSingleLine, m_calloutText);
                const int padH = 9;
                const int padV = 3;
                const int pillW = textSz.width() + padH * 2;
                const int pillH = textSz.height() + padV * 2;

                int pillX = m_targetRect.right() - pillW;
                int pillY = m_targetRect.top() - pillH - 6;
                if (pillY < 8) {
                    pillY = m_targetRect.bottom() + 6;
                }
                if (pillY + pillH > full.bottom() - 8) {
                    pillY = m_targetRect.top() + 6;
                }
                pillX = qBound(8, pillX, qMax(8, full.right() - pillW - 8));

                const QRect pillRect(pillX, pillY, pillW, pillH);
                p.setPen(QPen(border, 1.0));
                p.setBrush(QColor(43, 43, 43, 242));
                p.drawRoundedRect(QRectF(pillRect).adjusted(0.5, 0.5, -0.5, -0.5), 5.0, 5.0);

                p.setPen(QColor(242, 242, 242));
                p.drawText(pillRect, Qt::AlignCenter, m_calloutText);
            }
        }
    }

private:
    QRect m_targetRect;
    QRect m_previewBrightRect;
    bool m_hasTarget = false;
    bool m_isNewStep = false;
    qreal m_pulsePhase = 0.0;
    QString m_calloutText;
};

// ============================================================================
// TutorialGuideCard: 悬浮可拖动、可折叠的 Fluent 深色引导卡片
// ============================================================================
class TutorialGuideCard : public QWidget {
public:
    explicit TutorialGuideCard(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("tutorialCard"));
        setAttribute(Qt::WA_TranslucentBackground, true);
        setMouseTracking(true);

        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(kCardShadowMargin, kCardShadowMargin, kCardShadowMargin, kCardShadowMargin);
        outer->setSpacing(0);

        m_surface = new QFrame(this);
        m_surface->setObjectName(QStringLiteral("tutorialCardSurface"));
        // 仅设置卡片容器与辅助元素样式；按钮保留原生 FluentUI3Style 绘制（含 accent 属性）以完全融入主界面
        m_surface->setStyleSheet(QStringLiteral(
            "QFrame#tutorialCardSurface {"
            "  background-color: #2b2b2b;"
            "  border: 1px solid #3f3f3f;"
            "  border-radius: 8px;"
            "}"
            "QScrollArea { background: transparent; border: none; }"
            "QWidget#tutorialScrollBody { background: transparent; }"
            "QProgressBar {"
            "  background-color: #383838;"
            "  border: none;"
            "  border-radius: 1px;"
            "}"
            "QProgressBar::chunk {"
            "  background-color: #4ca0e0;"
            "  border-radius: 1px;"
            "}"));

        auto* cardLay = new QVBoxLayout(m_surface);
        cardLay->setContentsMargins(14, 11, 14, 12);
        cardLay->setSpacing(9);

        // --- 顶部拖动栏 ---
        m_headerBar = new QWidget(m_surface);
        m_headerBar->setCursor(Qt::SizeAllCursor);
        auto* headerLay = new QHBoxLayout(m_headerBar);
        headerLay->setContentsMargins(0, 0, 0, 0);
        headerLay->setSpacing(6);

        m_stepPill = new QLabel(m_headerBar);
        m_stepPill->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
        m_stepPill->setStyleSheet(QStringLiteral(
            "QLabel { background-color: #353535; color: #d6d6d6;"
            "  border: 1px solid #454545; border-radius: 4px;"
            "  padding: 2px 8px; font-size: 12px; }"));
        headerLay->addWidget(m_stepPill);

        m_newBadge = new QLabel(m_headerBar);
        m_newBadge->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
        m_newBadge->setStyleSheet(QStringLiteral(
            "QLabel { background-color: #3a3426; color: #e2c67d;"
            "  border: 1px solid #5c5034; border-radius: 4px;"
            "  padding: 2px 7px; font-weight: 600; font-size: 11px; }"));
        m_newBadge->hide();
        headerLay->addWidget(m_newBadge);

        m_collapsedTitle = new QLabel(m_headerBar);
        m_collapsedTitle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_collapsedTitle->setStyleSheet(QStringLiteral("QLabel { color: #f0f0f0; font-weight: 600; background: transparent; }"));
        m_collapsedTitle->hide();
        headerLay->addWidget(m_collapsedTitle, 1);

        m_headerSpacer = new QWidget(m_headerBar);
        m_headerSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        headerLay->addWidget(m_headerSpacer, 1);

        m_btnScale = new QPushButton(m_headerBar);
        m_btnScale->setObjectName(QStringLiteral("tutorialScale"));
        m_btnScale->setCursor(Qt::PointingHandCursor);
        m_btnScale->setFixedHeight(26);
        headerLay->addWidget(m_btnScale);

        m_btnChapters = new QPushButton(m_headerBar);
        m_btnChapters->setObjectName(QStringLiteral("tutorialChapters"));
        m_btnChapters->setCursor(Qt::PointingHandCursor);
        m_btnChapters->setFixedHeight(26);
        headerLay->addWidget(m_btnChapters);

        m_btnCollapse = new QPushButton(m_headerBar);
        m_btnCollapse->setObjectName(QStringLiteral("tutorialCollapse"));
        m_btnCollapse->setCursor(Qt::PointingHandCursor);
        m_btnCollapse->setFixedHeight(26);
        headerLay->addWidget(m_btnCollapse);

        m_btnClose = new QPushButton(QStringLiteral("×"), m_headerBar);
        m_btnClose->setObjectName(QStringLiteral("tutorialClose"));
        m_btnClose->setCursor(Qt::PointingHandCursor);
        m_btnClose->setFixedSize(28, 26);
        headerLay->addWidget(m_btnClose);

        cardLay->addWidget(m_headerBar);

        // --- 进度条 ---
        m_progress = new QProgressBar(m_surface);
        m_progress->setTextVisible(false);
        m_progress->setFixedHeight(3);
        cardLay->addWidget(m_progress);

        // --- 主体区域（可折叠） ---
        m_bodyContainer = new QWidget(m_surface);
        auto* bodyOuter = new QVBoxLayout(m_bodyContainer);
        bodyOuter->setContentsMargins(0, 0, 0, 0);
        bodyOuter->setSpacing(8);

        m_titleLabel = new QLabel(m_bodyContainer);
        m_titleLabel->setWordWrap(true);
        m_titleLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        m_titleLabel->setStyleSheet(QStringLiteral("QLabel { font-size: 15px; font-weight: 600; color: #f3f3f3; background: transparent; }"));
        bodyOuter->addWidget(m_titleLabel);

        // 动态状态条（实时反馈当前模式/沉金比例/是否导入）
        m_statusBanner = new QLabel(m_bodyContainer);
        m_statusBanner->setWordWrap(true);
        m_statusBanner->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        m_statusBanner->hide();
        bodyOuter->addWidget(m_statusBanner);

        // 本步实时检测指标清单（未达标时锁定“下一步”）
        m_checklistLabel = new QLabel(m_bodyContainer);
        m_checklistLabel->setWordWrap(true);
        m_checklistLabel->setTextFormat(Qt::RichText);
        m_checklistLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        m_checklistLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        m_checklistLabel->hide();
        bodyOuter->addWidget(m_checklistLabel);

        // 可滚动正文 + 建议区，确保在 150% 缩放或小屏下也不截断文字
        m_bodyScroll = new QScrollArea(m_bodyContainer);
        m_bodyScroll->setWidgetResizable(true);
        m_bodyScroll->setFrameShape(QFrame::NoFrame);
        m_bodyScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_bodyScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

        m_scrollBodyWidget = new QWidget(m_bodyScroll);
        m_scrollBodyWidget->setObjectName(QStringLiteral("tutorialScrollBody"));
        auto* scrollLay = new QVBoxLayout(m_scrollBodyWidget);
        scrollLay->setContentsMargins(0, 0, 4, 0);
        scrollLay->setSpacing(8);

        m_bodyLabel = new QLabel(m_scrollBodyWidget);
        m_bodyLabel->setWordWrap(true);
        m_bodyLabel->setTextFormat(Qt::RichText);
        m_bodyLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        m_bodyLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        m_bodyLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_bodyLabel->setStyleSheet(QStringLiteral("QLabel { color: #d8d8d8; background: transparent; line-height: 1.45; }"));
        scrollLay->addWidget(m_bodyLabel, 0, Qt::AlignTop);

        m_tipBox = new QFrame(m_scrollBodyWidget);
        m_tipBox->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        m_tipBox->setStyleSheet(QStringLiteral(
            "QFrame { background-color: #232323;"
            "  border: 1px solid #383838;"
            "  border-left: 3px solid #4ca0e0;"
            "  border-radius: 6px; }"));
        auto* tipLay = new QVBoxLayout(m_tipBox);
        tipLay->setContentsMargins(10, 8, 10, 8);
        tipLay->setSpacing(2);
        m_tipLabel = new QLabel(m_tipBox);
        m_tipLabel->setWordWrap(true);
        m_tipLabel->setTextFormat(Qt::RichText);
        m_tipLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        m_tipLabel->setStyleSheet(QStringLiteral("QLabel { color: #c8c8c8; border: none; background: transparent; }"));
        tipLay->addWidget(m_tipLabel);
        scrollLay->addWidget(m_tipBox, 0, Qt::AlignTop);
        scrollLay->addStretch(1);

        m_bodyScroll->setWidget(m_scrollBodyWidget);
        bodyOuter->addWidget(m_bodyScroll, 1);

        // 快捷操作按钮行（可选，沿用原生 Fluent 按钮风格）
        m_btnQuickAction = new QPushButton(m_bodyContainer);
        m_btnQuickAction->setObjectName(QStringLiteral("tutorialQuickAction"));
        m_btnQuickAction->setCursor(Qt::PointingHandCursor);
        m_btnQuickAction->setMinimumHeight(30);
        m_btnQuickAction->hide();
        bodyOuter->addWidget(m_btnQuickAction);

        // --- 底部导航栏 ---
        auto* footerLay = new QHBoxLayout;
        footerLay->setContentsMargins(0, 2, 0, 0);
        footerLay->setSpacing(8);

        m_btnSkip = new QPushButton(m_bodyContainer);
        m_btnSkip->setObjectName(QStringLiteral("tutorialSkip"));
        m_btnSkip->setCursor(Qt::PointingHandCursor);
        m_btnSkip->setFlat(true);
        m_btnSkip->setMinimumHeight(30);
        footerLay->addWidget(m_btnSkip);

        footerLay->addStretch(1);

        m_btnPrev = new QPushButton(m_bodyContainer);
        m_btnPrev->setObjectName(QStringLiteral("tutorialPrev"));
        m_btnPrev->setCursor(Qt::PointingHandCursor);
        m_btnPrev->setMinimumHeight(30);
        footerLay->addWidget(m_btnPrev);

        m_btnNext = new QPushButton(m_bodyContainer);
        m_btnNext->setObjectName(QStringLiteral("tutorialNext"));
        m_btnNext->setCursor(Qt::PointingHandCursor);
        m_btnNext->setProperty("accent", true); // 与主界面“导出图纸”一致的 Fluent 强调色按钮
        m_btnNext->setMinimumHeight(30);
        footerLay->addWidget(m_btnNext);

        bodyOuter->addLayout(footerLay);
        cardLay->addWidget(m_bodyContainer);

        outer->addWidget(m_surface);
        hide();
    }

    QPushButton* scaleButton() const { return m_btnScale; }
    QPushButton* chaptersButton() const { return m_btnChapters; }
    QPushButton* collapseButton() const { return m_btnCollapse; }
    QPushButton* closeButton() const { return m_btnClose; }
    QPushButton* skipButton() const { return m_btnSkip; }
    QPushButton* prevButton() const { return m_btnPrev; }
    QPushButton* nextButton() const { return m_btnNext; }
    QPushButton* quickActionButton() const { return m_btnQuickAction; }

    void setUserScale(double scale)
    {
        m_userScale = qBound(0.65, scale, 1.35);
        applyScaleFonts();
    }

    double userScale() const { return m_userScale; }

    void applyScaleFonts()
    {
        const int basePx = qMax(10, qApp ? qApp->font().pixelSize() : 13);
        const double appScale = qBound(0.80, double(basePx) / 13.0, 1.45);
        const double s = qBound(0.60, appScale * m_userScale, 1.65);

        const int bodyPx  = qMax(9, qRound(13.0 * s));
        const int smallPx = qMax(9, qRound(12.0 * s));
        const int microPx = qMax(8, qRound(11.0 * s));
        const int titlePx = qMax(11, qRound(15.0 * s));
        const int hdrBtnH = qMax(22, qRound(26.0 * s));
        const int ftrBtnH = qMax(24, qRound(30.0 * s));

        QFont btnFont = qApp ? qApp->font() : font();
        btnFont.setPixelSize(smallPx);
        for (QPushButton* b : {m_btnScale, m_btnChapters, m_btnCollapse, m_btnClose,
                               m_btnQuickAction, m_btnSkip, m_btnPrev, m_btnNext}) {
            if (b) b->setFont(btnFont);
        }
        m_btnScale->setFixedHeight(hdrBtnH);
        m_btnChapters->setFixedHeight(hdrBtnH);
        m_btnCollapse->setFixedHeight(hdrBtnH);
        m_btnClose->setFixedSize(qMax(24, qRound(28.0 * s)), hdrBtnH);
        m_btnQuickAction->setMinimumHeight(ftrBtnH);
        m_btnSkip->setMinimumHeight(ftrBtnH);
        m_btnPrev->setMinimumHeight(ftrBtnH);
        m_btnNext->setMinimumHeight(ftrBtnH);

        QFont bodyFont = btnFont;
        bodyFont.setPixelSize(bodyPx);
        m_bodyLabel->setFont(bodyFont);
        m_tipLabel->setFont(bodyFont);
        m_collapsedTitle->setFont(btnFont);

        m_stepPill->setStyleSheet(QStringLiteral(
            "QLabel { background-color: #353535; color: #d6d6d6;"
            "  border: 1px solid #454545; border-radius: 4px;"
            "  padding: 2px 7px; font-size: %1px; }").arg(smallPx));
        m_titleLabel->setStyleSheet(QStringLiteral(
            "QLabel { font-size: %1px; font-weight: 600; color: #f3f3f3; background: transparent; }").arg(titlePx));
        m_bodyLabel->setStyleSheet(QStringLiteral(
            "QLabel { color: #d8d8d8; background: transparent; font-size: %1px; line-height: 1.42; }").arg(bodyPx));
        m_tipLabel->setStyleSheet(QStringLiteral(
            "QLabel { color: #c8c8c8; border: none; background: transparent; font-size: %1px; }").arg(smallPx));

        m_cachedSmallPx = smallPx;
        m_cachedMicroPx = microPx;
        // 强制下次刷新状态条与清单的字号样式
        m_lastChecklistKey.clear();
        m_lastStatusTone = -1;
    }

    void setStepContent(int index,
                        int total,
                        const QString& badge,
                        bool isNew,
                        bool isOptional,
                        const QString& title,
                        const QString& bodyHtml,
                        const QString& tipHtml,
                        const QString& customNextText,
                        bool collapsed)
    {
        m_stepPill->setText(badge.isEmpty()
            ? AppLang::tr("步骤 %1 / %2", "Step %1 / %2").arg(index + 1).arg(total)
            : AppLang::tr("步骤 %1/%2 · %3", "Step %1/%2 · %3").arg(index + 1).arg(total).arg(badge));
        if (isOptional) {
            m_newBadge->setText(AppLang::tr("选做", "Optional"));
            m_newBadge->setStyleSheet(QStringLiteral(
                "QLabel { background-color: #323232; color: #bdbdbd;"
                "  border: 1px solid #484848; border-radius: 4px;"
                "  padding: 2px 6px; font-weight: 600; font-size: %1px; }").arg(m_cachedMicroPx));
            m_newBadge->setVisible(!collapsed);
        } else {
            m_newBadge->setText(AppLang::tr("新版", "NEW"));
            m_newBadge->setStyleSheet(QStringLiteral(
                "QLabel { background-color: #3a3426; color: #e2c67d;"
                "  border: 1px solid #5c5034; border-radius: 4px;"
                "  padding: 2px 6px; font-weight: 600; font-size: %1px; }").arg(m_cachedMicroPx));
            m_newBadge->setVisible(isNew && !collapsed);
        }

        m_collapsedFullTitle = title;
        m_collapsedTitle->setText(title);
        m_titleLabel->setText(title);
        m_bodyLabel->setText(bodyHtml);

        const bool hasTip = !tipHtml.trimmed().isEmpty();
        m_tipLabel->setText(tipHtml);
        m_tipBox->setVisible(hasTip);

        m_progress->setRange(0, qMax(1, total));
        m_progress->setValue(index + 1);
        m_progress->setVisible(!collapsed);

        m_btnScale->setText(QStringLiteral("%1% ▾").arg(qRound(m_userScale * 100.0)));
        m_btnScale->setToolTip(AppLang::tr("调整新手引导窗口缩放比例（也可在卡片上按住 Ctrl+滚轮缩放，防止特殊 DPI 设备遮挡或卡住）",
                                           "Adjust guide card scale (or Ctrl+Wheel on card) for custom DPI displays"));
        m_btnChapters->setText(AppLang::tr("目录 ▾", "Steps ▾"));
        m_btnChapters->setToolTip(AppLang::tr("快速跳转到任意步骤", "Jump to any step"));
        m_btnCollapse->setText(collapsed ? AppLang::tr("展开", "Expand") : AppLang::tr("收起", "Fold"));
        m_btnCollapse->setToolTip(collapsed
            ? AppLang::tr("展开引导卡片", "Expand guide card")
            : AppLang::tr("临时收起引导卡以便查看全图", "Fold guide card temporarily"));
        m_btnClose->setToolTip(AppLang::tr("关闭引导（可随时在“选项”菜单重新打开）", "Close guide (reopen anytime in Option menu)"));

        // 紧凑固定顶部功能按钮宽度，避免在中文/英文带角标时挤压步骤胶囊；缩放变更时先清除旧最小宽度
        const QFontMetrics btnFm(m_btnChapters->font());
        m_btnScale->setFixedWidth(btnFm.horizontalAdvance(m_btnScale->text()) + 22);
        m_btnChapters->setFixedWidth(btnFm.horizontalAdvance(m_btnChapters->text()) + 22);
        m_btnCollapse->setFixedWidth(btnFm.horizontalAdvance(m_btnCollapse->text()) + 22);
        m_stepPill->setMinimumWidth(0);
        m_newBadge->setMinimumWidth(0);
        m_stepPill->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        m_newBadge->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        m_wantNewBadge = m_newBadge->isVisible();

        m_btnSkip->setText(AppLang::tr("跳过教程", "Skip"));
        m_btnSkip->setVisible(index + 1 < total);
        m_btnPrev->setText(AppLang::tr("上一步", "Back"));
        m_btnPrev->setEnabled(index > 0);
        if (!customNextText.isEmpty()) {
            m_btnNext->setText(customNextText);
        } else {
            m_btnNext->setText((index + 1 >= total)
                ? AppLang::tr("完成引导", "Finish")
                : AppLang::tr("下一步 →", "Next →"));
        }

        m_collapsedTitle->setVisible(collapsed);
        m_headerSpacer->setVisible(!collapsed);
        m_bodyContainer->setVisible(!collapsed);

        if (m_bodyScroll && m_bodyScroll->verticalScrollBar()) {
            m_bodyScroll->verticalScrollBar()->setValue(0);
        }
    }

    bool setChecklist(const QVector<TutorialStep::CheckItem>& items, bool canAdvance)
    {
        // 生成稳定的快照指纹，仅在内容变化时刷新控件，避免 60ms 同步定时器抖动
        QString key = canAdvance ? QStringLiteral("1|") : QStringLiteral("0|");
        for (const auto& it : items) {
            key += (it.done ? QLatin1Char('T') : QLatin1Char('F'));
            key += (it.optional ? QLatin1Char('O') : QLatin1Char('R'));
            key += it.label;
            key += QLatin1Char('\n');
        }
        m_btnNext->setEnabled(canAdvance);
        m_btnNext->setToolTip(canAdvance
            ? QString()
            : AppLang::tr("请先完成上方待完成的操作指标后进入下一步",
                          "Complete the required actions above to continue"));

        if (m_lastChecklistKey == key) return false;
        m_lastChecklistKey = key;

        if (items.isEmpty()) {
            m_checklistLabel->hide();
            return true;
        }

        QString html;
        html.reserve(512);
        for (int i = 0; i < items.size(); ++i) {
            const auto& it = items[i];
            if (i > 0) html += QStringLiteral("<br>");
            if (it.done) {
                html += QStringLiteral("<span style='color:#93d69e; font-weight:600;'>✓</span> "
                                       "<span style='color:#c9decb;'>%1</span>")
                            .arg(it.label.toHtmlEscaped());
            } else {
                html += QStringLiteral("<span style='color:#e2c67d; font-weight:600;'>○</span> "
                                       "<span style='color:#e2e2e2;'>%1</span>")
                            .arg(it.label.toHtmlEscaped());
            }
        }
        if (!canAdvance) {
            html += QStringLiteral("<div style='margin-top:4px; color:#9a9a9a; font-size:11px;'>%1</div>")
                        .arg(AppLang::tr("完成以上必做操作即可解锁「下一步」",
                                         "Complete the required checks above to unlock Next").toHtmlEscaped());
        }

        if (canAdvance) {
            m_checklistLabel->setStyleSheet(QStringLiteral(
                "QLabel { background-color: #242d26; color: #c9decb;"
                "  border: 1px solid #354c3a; border-radius: 5px; padding: 6px 9px; font-size: %1px; }").arg(m_cachedSmallPx));
        } else {
            m_checklistLabel->setStyleSheet(QStringLiteral(
                "QLabel { background-color: #242424; color: #dcdcdc;"
                "  border: 1px solid #404040; border-radius: 5px; padding: 6px 9px; font-size: %1px; }").arg(m_cachedSmallPx));
        }
        m_checklistLabel->setText(html);
        m_checklistLabel->show();
        return true;
    }

    void setLiveStatus(const TutorialStep::LiveStatus& status)
    {
        if (m_lastStatusTone == int(status.tone) && m_lastStatusText == status.text) return;
        m_lastStatusTone = int(status.tone);
        m_lastStatusText = status.text;

        if (status.tone == TutorialStep::LiveStatus::Tone::None || status.text.isEmpty()) {
            m_statusBanner->hide();
            return;
        }

        QString style;
        switch (status.tone) {
        case TutorialStep::LiveStatus::Tone::Success:
            style = QStringLiteral(
                "QLabel { background-color: #242d26; color: #a7d9b0;"
                "  border: 1px solid #354c3a; border-radius: 5px; padding: 6px 9px; font-size: %1px; }").arg(m_cachedSmallPx);
            break;
        case TutorialStep::LiveStatus::Tone::Warning:
            style = QStringLiteral(
                "QLabel { background-color: #302b20; color: #e6cc8a;"
                "  border: 1px solid #52462d; border-radius: 5px; padding: 6px 9px; font-size: %1px; }").arg(m_cachedSmallPx);
            break;
        case TutorialStep::LiveStatus::Tone::Info:
        default:
            style = QStringLiteral(
                "QLabel { background-color: #242424; color: #cfcfcf;"
                "  border: 1px solid #3a3a3a; border-radius: 5px; padding: 6px 9px; font-size: %1px; }").arg(m_cachedSmallPx);
            break;
        }
        m_statusBanner->setStyleSheet(style);
        m_statusBanner->setText(status.text);
        m_statusBanner->show();
    }

    void setQuickAction(const TutorialStep::QuickAction& action)
    {
        m_quickCallback = action.onTriggered;
        if (m_lastQuickVisible == action.visible
            && m_lastQuickEnabled == action.enabled
            && m_lastQuickAccent == action.accent
            && m_lastQuickLabel == action.label) {
            return;
        }
        m_lastQuickVisible = action.visible;
        m_lastQuickEnabled = action.enabled;
        m_lastQuickAccent = action.accent;
        m_lastQuickLabel = action.label;
        m_btnQuickAction->setVisible(action.visible);
        m_btnQuickAction->setEnabled(action.enabled);
        m_btnQuickAction->setText(action.label);
        if (m_btnQuickAction->property("accent").toBool() != action.accent) {
            m_btnQuickAction->setProperty("accent", action.accent);
            if (m_btnQuickAction->style()) {
                m_btnQuickAction->style()->unpolish(m_btnQuickAction);
                m_btnQuickAction->style()->polish(m_btnQuickAction);
            }
            m_btnQuickAction->update();
        }
    }

    void invokeQuickAction()
    {
        if (m_quickCallback) m_quickCallback();
    }

    void fitToBounds(const QRect& bounds, bool collapsed)
    {
        const int baseFontPx = qMax(10, qApp ? qApp->font().pixelSize() : 13);
        const double appScale = qBound(0.80, double(baseFontPx) / 13.0, 1.45);
        const double scale = qBound(0.60, appScale * m_userScale, 1.65);
        const int maxAvailW = qMax(280, bounds.width() - 16);
        const int maxAvailH = qMax(200, bounds.height() - 18);

        const int desiredW = qRound((collapsed ? 480.0 : 510.0) * scale);
        const int pillW = m_stepPill->sizeHint().width();
        const int badgeW = m_wantNewBadge ? m_newBadge->sizeHint().width() : 0;
        const int fixedHeaderBtnsW = m_btnScale->width() + m_btnChapters->width()
            + m_btnCollapse->width() + m_btnClose->width();
        const int neededHeaderWithBadge = pillW + badgeW + fixedHeaderBtnsW + kCardShadowMargin * 2 + 64;
        const int neededHeaderNoBadge   = pillW + fixedHeaderBtnsW + kCardShadowMargin * 2 + 56;
        const int minCardW = qMin(maxAvailW, qMax(310, neededHeaderNoBadge));
        const int targetW = qBound(minCardW, desiredW, qMin(720, maxAvailW));
        if (!collapsed) {
            m_newBadge->setVisible(m_wantNewBadge && targetW >= neededHeaderWithBadge);
        }
        setFixedWidth(targetW);

        if (collapsed) {
            const int headerControlsW = m_stepPill->sizeHint().width()
                + m_btnScale->width() + m_btnChapters->width()
                + m_btnCollapse->width() + m_btnClose->width() + 72;
            const int availTitleW = qMax(40, targetW - kCardShadowMargin * 2 - headerControlsW);
            const QFontMetrics tfm(m_collapsedTitle->font());
            m_collapsedTitle->setText(tfm.elidedText(m_collapsedFullTitle, Qt::ElideRight, availTitleW));
            setMinimumHeight(0);
            setMaximumHeight(QWIDGETSIZE_MAX);
            adjustSize();
            resize(targetW, qMin(maxAvailH, sizeHint().height()));
            return;
        }

        // 精确计算顶部/标题/状态条/快捷按钮/底部栏占用的固定高度，确保在任何高分屏/特殊 DPI 下
        // 底部导航与缩放按钮都绝不越界或卡死
        const int innerTextW = qMax(180, targetW - kCardShadowMargin * 2 - 28);
        m_titleLabel->setMaximumWidth(innerTextW);
        m_statusBanner->setMaximumWidth(innerTextW);
        m_statusBanner->setMinimumHeight(0);
        m_statusBanner->setMaximumHeight(QWIDGETSIZE_MAX);
        m_checklistLabel->setMaximumWidth(innerTextW);
        m_checklistLabel->setMinimumHeight(0);
        m_checklistLabel->setMaximumHeight(QWIDGETSIZE_MAX);

        const QFontMetrics titleFm(m_titleLabel->font());
        const int titleH = titleFm.boundingRect(QRect(0, 0, innerTextW, 1000), Qt::TextWordWrap, m_titleLabel->text()).height() + 4;

        int statusH = 0;
        if (!m_statusBanner->isHidden()) {
            const QFontMetrics statusFm(m_statusBanner->font());
            const int textH = statusFm.boundingRect(QRect(0, 0, qMax(100, innerTextW - 20), 1000),
                                                    Qt::TextWordWrap, m_statusBanner->text()).height();
            statusH = qMax(24, textH + 14);
            m_statusBanner->setFixedHeight(statusH);
        }

        int checklistH = 0;
        if (!m_checklistLabel->isHidden()) {
            const int ch = m_checklistLabel->hasHeightForWidth()
                ? m_checklistLabel->heightForWidth(innerTextW)
                : m_checklistLabel->sizeHint().height();
            checklistH = qMax(26, ch + 4);
            m_checklistLabel->setFixedHeight(checklistH);
        }

        const int hdrH = m_btnCollapse ? m_btnCollapse->height() : 26;
        const int ftrH = m_btnNext ? m_btnNext->minimumHeight() : 30;
        const int quickH = m_btnQuickAction->isHidden() ? 0 : (m_btnQuickAction->minimumHeight() + 8);
        const int headerAndFooterH = kCardShadowMargin * 2
            + 23 /* cardLay vertical margins */
            + hdrH
            + 3  /* progress */
            + 18 /* cardLay spacings */
            + titleH + 8
            + (statusH > 0 ? (statusH + 8) : 0)
            + (checklistH > 0 ? (checklistH + 8) : 0)
            + quickH
            + ftrH + 6 /* footer + spacing */
            + 10 /* safety buffer */;

        const int maxScrollH = qMax(54, maxAvailH - headerAndFooterH);

        // 先按无滚动条宽度测一次自然高度，如果超过 maxScrollH 再留出滚动条宽度重测
        auto measureScrollContent = [&](int scrollInnerW) -> int {
            const int safeW = qMax(140, scrollInnerW);
            m_bodyLabel->setMaximumWidth(safeW);
            m_tipLabel->setMaximumWidth(qMax(100, safeW - 24));
            m_scrollBodyWidget->setFixedWidth(safeW);
            if (m_scrollBodyWidget->layout()) m_scrollBodyWidget->layout()->activate();
            const int bodyH = m_bodyLabel->hasHeightForWidth()
                ? m_bodyLabel->heightForWidth(safeW)
                : m_bodyLabel->sizeHint().height();
            int tipH = 0;
            if (!m_tipBox->isHidden()) {
                const int tlH = m_tipLabel->hasHeightForWidth()
                    ? m_tipLabel->heightForWidth(qMax(100, safeW - 24))
                    : m_tipLabel->sizeHint().height();
                tipH = tlH + 20;
            }
            return bodyH + (tipH > 0 ? (10 + tipH) : 0) + 12;
        };

        int contentH = measureScrollContent(innerTextW - 6);
        const bool needScroll = (contentH > maxScrollH);
        if (needScroll) {
            contentH = measureScrollContent(innerTextW - 20);
        }

        const int appliedScrollH = qMin(contentH, maxScrollH);
        m_bodyScroll->setFixedHeight(appliedScrollH);
        m_bodyScroll->setVerticalScrollBarPolicy(needScroll ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
        m_scrollBodyWidget->setMinimumHeight(contentH);
        m_scrollBodyWidget->adjustSize();

        if (m_surface && m_surface->layout()) m_surface->layout()->activate();
        if (layout()) layout()->activate();
        adjustSize();
        const int naturalH = qMax(sizeHint().height(), headerAndFooterH + appliedScrollH);
        const int finalH = qMin(maxAvailH, naturalH);
        setMinimumHeight(0);
        setMaximumHeight(maxAvailH);
        resize(targetW, finalH);
    }

    std::function<void()> onUserDragged;
    std::function<void(int)> onWheelScaleDelta;

protected:
    void paintEvent(QPaintEvent*) override
    {
        // 手绘多层柔和阴影（不依赖 QGraphicsDropShadowEffect，避免与 QOpenGLWidget 叠层闪烁）
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF cardRect = QRectF(rect()).adjusted(
            kCardShadowMargin, kCardShadowMargin, -kCardShadowMargin, -kCardShadowMargin);
        for (int i = 5; i >= 1; --i) {
            const qreal spread = i * 1.6;
            const int alpha = qMax(6, 26 - i * 4);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, alpha));
            p.drawRoundedRect(cardRect.adjusted(-spread, -spread + 2.0, spread, spread + 3.0),
                              12.0 + spread * 0.4, 12.0 + spread * 0.4);
        }
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && m_headerBar) {
            const QPoint local = mouseLocalPos(event);
            const QRect headerRect(m_headerBar->mapTo(this, QPoint(0, 0)), m_headerBar->size());
            if (headerRect.contains(local)) {
                m_dragging = true;
                m_dragOffset = mouseGlobalPos(event) - pos();
                event->accept();
                return;
            }
        }
        QWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (m_dragging && parentWidget()) {
            const QPoint wanted = mouseGlobalPos(event) - m_dragOffset;
            move(wanted);
            if (onUserDragged) onUserDragged();
            event->accept();
            return;
        }
        QWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && m_dragging) {
            m_dragging = false;
            event->accept();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

    void wheelEvent(QWheelEvent* event) override
    {
        if ((event->modifiers() & Qt::ControlModifier) && onWheelScaleDelta) {
            const int dy = event->angleDelta().y();
            if (dy != 0) {
                onWheelScaleDelta(dy > 0 ? 1 : -1);
                event->accept();
                return;
            }
        }
        QWidget::wheelEvent(event);
    }

private:
    QFrame* m_surface = nullptr;
    QWidget* m_headerBar = nullptr;
    QLabel* m_stepPill = nullptr;
    QLabel* m_newBadge = nullptr;
    QLabel* m_collapsedTitle = nullptr;
    QWidget* m_headerSpacer = nullptr;
    QPushButton* m_btnScale = nullptr;
    QPushButton* m_btnChapters = nullptr;
    QPushButton* m_btnCollapse = nullptr;
    QPushButton* m_btnClose = nullptr;
    QProgressBar* m_progress = nullptr;
    QWidget* m_bodyContainer = nullptr;
    QLabel* m_titleLabel = nullptr;
    QLabel* m_statusBanner = nullptr;
    QLabel* m_checklistLabel = nullptr;
    QScrollArea* m_bodyScroll = nullptr;
    QWidget* m_scrollBodyWidget = nullptr;
    QLabel* m_bodyLabel = nullptr;
    QFrame* m_tipBox = nullptr;
    QLabel* m_tipLabel = nullptr;
    QPushButton* m_btnQuickAction = nullptr;
    QPushButton* m_btnSkip = nullptr;
    QPushButton* m_btnPrev = nullptr;
    QPushButton* m_btnNext = nullptr;

    std::function<void()> m_quickCallback;
    QString m_collapsedFullTitle;
    QString m_lastChecklistKey;
    int m_lastStatusTone = -1;
    QString m_lastStatusText;
    bool m_lastQuickVisible = false;
    bool m_lastQuickEnabled = true;
    bool m_lastQuickAccent = false;
    bool m_wantNewBadge = false;
    QString m_lastQuickLabel;
    double m_userScale = 1.0;
    int m_cachedSmallPx = 12;
    int m_cachedMicroPx = 11;

    bool m_dragging = false;
    QPoint m_dragOffset;
};

// ============================================================================
// TutorialGuideController
// ============================================================================
TutorialGuideController::TutorialGuideController(QMainWindow* mainWindow,
                                                 QWidget* previewPanel,
                                                 QScrollArea* controlScroll,
                                                 QObject* parent)
    : QObject(parent)
    , m_mainWindow(mainWindow)
    , m_previewPanel(previewPanel)
    , m_controlScroll(controlScroll)
{
    m_overlay = new TutorialHighlightOverlay(mainWindow);
    m_card = new TutorialGuideCard(mainWindow);
    m_cardScale = savedCardScale();
    m_card->setUserScale(m_cardScale);

    connect(m_card->scaleButton(), &QPushButton::clicked, this, [this]() {
        if (!m_card) return;
        QMenu menu(m_card);
        const double presets[] = {0.65, 0.75, 0.85, 1.0, 1.15, 1.30};
        for (double s : presets) {
            const int pct = qRound(s * 100.0);
            const QString label = qFuzzyCompare(s, 1.0)
                ? AppLang::tr("%1%（默认）", "%1% (Default)").arg(pct)
                : QStringLiteral("%1%").arg(pct);
            QAction* act = menu.addAction(label);
            act->setCheckable(true);
            act->setChecked(std::abs(m_cardScale - s) < 0.03);
            connect(act, &QAction::triggered, this, [this, s]() {
                setCardScale(s, true);
            });
        }
        menu.exec(m_card->scaleButton()->mapToGlobal(QPoint(0, m_card->scaleButton()->height() + 2)));
    });

    m_card->onWheelScaleDelta = [this](int dir) {
        setCardScale(m_cardScale + (dir > 0 ? 0.05 : -0.05), true);
    };

    connect(m_card->nextButton(), &QPushButton::clicked, this, [this]() {
        if (!canAdvanceCurrentStep()) return;
        if (m_currentStep + 1 >= m_steps.size()) {
            finish(true);
        } else {
            nextStep();
        }
    });
    connect(m_card->prevButton(), &QPushButton::clicked, this, &TutorialGuideController::prevStep);
    auto confirmSkipOrClose = [this]() {
        if (!m_active) return;
        const bool isLastStep = (!m_steps.isEmpty() && m_currentStep + 1 >= m_steps.size());
        if (!isLastStep) {
            QMessageBox box(m_mainWindow);
            box.setIcon(QMessageBox::Question);
            box.setWindowTitle(AppLang::tr("确认跳过新手教程", "Skip Interactive Tutorial?"));
            box.setText(AppLang::tr(
                "确定要跳过当前新手调参引导教程吗？\n\n"
                "随时可以在顶部菜单「选项 → 新手调参引导教程」中重新打开基础教程或彩色双面艺术画教程。",
                "Are you sure you want to skip this interactive tuning tutorial?\n\n"
                "You can reopen either the Basic or Color Double-Sided tutorial anytime from:\n"
                "Option → Interactive Tuning Guides."));
            QPushButton* yesBtn = box.addButton(AppLang::tr("确定跳过", "Skip Tutorial"), QMessageBox::AcceptRole);
            QPushButton* noBtn  = box.addButton(AppLang::tr("继续学习", "Keep Going"), QMessageBox::RejectRole);
            box.setDefaultButton(noBtn);
            box.exec();
            if (box.clickedButton() != yesBtn) {
                return;
            }
        }
        finish(true);
    };
    connect(m_card->skipButton(), &QPushButton::clicked, this, confirmSkipOrClose);
    connect(m_card->closeButton(), &QPushButton::clicked, this, confirmSkipOrClose);
    connect(m_card->collapseButton(), &QPushButton::clicked, this, &TutorialGuideController::toggleCollapsed);
    connect(m_card->quickActionButton(), &QPushButton::clicked, this, [this]() {
        if (m_card) m_card->invokeQuickAction();
        QTimer::singleShot(220, this, [this]() {
            if (m_active) refreshGeometryAndStatus();
        });
    });

    connect(m_card->chaptersButton(), &QPushButton::clicked, this, [this]() {
        if (!m_card || m_steps.isEmpty()) return;
        QMenu menu(m_card);
        for (int i = 0; i < m_steps.size(); ++i) {
            const TutorialStep& st = m_steps[i];
            QString label = st.menuTitleText ? st.menuTitleText() : (st.titleText ? st.titleText() : st.id);
            if (st.isOptionalStep) {
                label += AppLang::tr("  [选做]", "  [Optional]");
            } else if (st.isNewFeature) {
                label += AppLang::tr("  [新版]", "  [NEW]");
            }
            QAction* act = menu.addAction(QStringLiteral("%1. %2").arg(i + 1).arg(label));
            act->setCheckable(true);
            act->setChecked(i == m_currentStep);
            connect(act, &QAction::triggered, this, [this, i]() {
                m_collapsed = false;
                goToStep(i);
            });
        }
        menu.exec(m_card->chaptersButton()->mapToGlobal(QPoint(0, m_card->chaptersButton()->height() + 2)));
    });

    m_card->onUserDragged = [this]() {
        m_userDraggedCard = true;
        clampCardToBounds();
    };

    m_syncTimer = new QTimer(this);
    m_syncTimer->setInterval(60);
    connect(m_syncTimer, &QTimer::timeout, this, [this]() {
        if (!m_active) return;
        m_pulsePhase += 0.20;
        if (m_pulsePhase > 6.28318530718) m_pulsePhase -= 6.28318530718;
        refreshGeometryAndStatus();
    });

    if (m_mainWindow) {
        m_mainWindow->installEventFilter(this);
    }
    if (m_controlScroll && m_controlScroll->verticalScrollBar()) {
        connect(m_controlScroll->verticalScrollBar(), &QScrollBar::valueChanged, this, [this]() {
            if (m_active && !m_inLayoutSync) refreshGeometryAndStatus();
        });
    }
}

TutorialGuideController::~TutorialGuideController() = default;

QString TutorialGuideController::settingsKey()
{
    return QStringLiteral("tutorial/completed");
}

QString TutorialGuideController::cardScaleSettingsKey()
{
    return QStringLiteral("tutorial/cardScale");
}

double TutorialGuideController::savedCardScale()
{
    return qBound(0.65, QSettings().value(cardScaleSettingsKey(), 1.0).toDouble(), 1.35);
}

void TutorialGuideController::setCardScale(double scale, bool persist)
{
    m_cardScale = qBound(0.65, scale, 1.35);
    if (persist) {
        QSettings s;
        s.setValue(cardScaleSettingsKey(), m_cardScale);
        s.sync();
    }
    if (m_card) {
        m_card->setUserScale(m_cardScale);
    }
    if (m_active) {
        applyCurrentStep(false);
    }
}

bool TutorialGuideController::isFirstRunCompleted()
{
    return QSettings().value(settingsKey(), false).toBool();
}

void TutorialGuideController::setFirstRunCompleted(bool completed)
{
    QSettings s;
    s.setValue(settingsKey(), completed);
    s.sync();
}

void TutorialGuideController::setSteps(QVector<TutorialStep> steps)
{
    m_steps = std::move(steps);
    if (m_active) {
        m_currentStep = qBound(0, m_currentStep, qMax(0, m_steps.size() - 1));
        applyCurrentStep(false);
    }
}

void TutorialGuideController::setExpandGroupCallback(std::function<void(QGroupBox*)> cb)
{
    m_expandGroupCb = std::move(cb);
}

QString TutorialGuideController::currentStepId() const
{
    if (m_currentStep >= 0 && m_currentStep < m_steps.size()) {
        return m_steps[m_currentStep].id;
    }
    return QString();
}

QVector<TutorialStep::CheckItem> TutorialGuideController::currentStepChecks() const
{
    if (m_currentStep >= 0 && m_currentStep < m_steps.size() && m_steps[m_currentStep].checkItems) {
        return m_steps[m_currentStep].checkItems();
    }
    return {};
}

bool TutorialGuideController::canAdvanceCurrentStep() const
{
    const auto items = currentStepChecks();
    for (const auto& it : items) {
        if (!it.optional && !it.done) return false;
    }
    return true;
}

void TutorialGuideController::start(int stepIndex, bool markCompletedOnDismiss)
{
    if (m_steps.isEmpty() || !m_mainWindow) return;

    m_active = true;
    m_collapsed = false;
    m_userDraggedCard = false;
    m_markCompletedOnDismiss = markCompletedOnDismiss;
    m_currentStep = qBound(0, stepIndex, m_steps.size() - 1);

    updateOverlayGeometry();
    m_overlay->show();
    m_overlay->raise();
    m_card->show();
    m_card->raise();
    m_syncTimer->start();

    applyCurrentStep(true);
    emit started();
}

void TutorialGuideController::finish(bool markCompleted)
{
    if (!m_active) return;
    m_active = false;
    if (m_syncTimer) m_syncTimer->stop();
    if (m_overlay) m_overlay->hide();
    if (m_card) m_card->hide();

    if (markCompleted && m_markCompletedOnDismiss) {
        setFirstRunCompleted(true);
    }
    emit closed(markCompleted);
}

void TutorialGuideController::goToStep(int index)
{
    if (m_steps.isEmpty()) return;
    const int prevStep = m_currentStep;
    m_currentStep = qBound(0, index, m_steps.size() - 1);
    if (!m_active) {
        start(m_currentStep, m_markCompletedOnDismiss);
        return;
    }
    // 点击下一步/上一步/目录跳步后不再重新归位：
    // 仅当用户从未拖动过且刚离开居中欢迎页(Center -> 非Center)时停靠一次，其余全部保持当前位置
    const bool leavingCenterIntro = !m_userDraggedCard
        && prevStep >= 0 && prevStep < m_steps.size()
        && m_steps[prevStep].dock == TutorialStep::DockHint::Center
        && m_steps[m_currentStep].dock != TutorialStep::DockHint::Center;
    applyCurrentStep(leavingCenterIntro);
}

void TutorialGuideController::nextStep()
{
    if (!canAdvanceCurrentStep()) return;
    if (m_currentStep + 1 < m_steps.size()) {
        goToStep(m_currentStep + 1);
    }
}

void TutorialGuideController::prevStep()
{
    if (m_currentStep > 0) {
        goToStep(m_currentStep - 1);
    }
}

void TutorialGuideController::toggleCollapsed()
{
    if (!m_active || !m_card) return;
    m_collapsed = !m_collapsed;
    applyCurrentStep(false);
}

void TutorialGuideController::refreshTexts()
{
    // 全局界面缩放会改变 qApp 字体；卡片字号/按钮高度缓存必须同步重算，否则外框变了文字仍是旧 px。
    // 必须在 m_active 判断之前执行：用户通常在教程未开启时切换缩放，卡片下次打开仍要用新字号。
    if (m_card) m_card->applyScaleFonts();
    if (!m_active) return;
    applyCurrentStep(false);
}

void TutorialGuideController::applyCurrentStep(bool resetCardPos)
{
    if (!m_active || !m_card || !m_overlay || m_currentStep < 0 || m_currentStep >= m_steps.size()) {
        return;
    }
    if (m_inLayoutSync) return;
    m_inLayoutSync = true;

    const TutorialStep& step = m_steps[m_currentStep];

    // 仅安全自动展开“非开关型”分组（例如基础参数、板框外形、图纸操作），
    // 不自动开启边缘/网点/细碎小点等开关型分组，避免打扰用户的实时参数。
    bool expandedNow = false;
    if (step.safeAutoExpandGroup && m_expandGroupCb) {
        if (QGroupBox* grp = step.safeAutoExpandGroup()) {
            m_expandGroupCb(grp);
            expandedNow = true;
        }
    }

    const QVector<QWidget*> targets = step.targetWidgets ? step.targetWidgets() : QVector<QWidget*>{};
    scrollControlToTargets(targets);
    if (expandedNow) {
        // 折叠动画为 180ms，动画结束后再二次滚动确保目标完全落入视野
        const int stepAtCall = m_currentStep;
        QTimer::singleShot(215, this, [this, stepAtCall]() {
            if (!m_active || m_currentStep != stepAtCall || m_currentStep >= m_steps.size()) return;
            const auto t = m_steps[m_currentStep].targetWidgets ? m_steps[m_currentStep].targetWidgets() : QVector<QWidget*>{};
            scrollControlToTargets(t);
            refreshGeometryAndStatus();
        });
    }

    m_card->setStepContent(
        m_currentStep,
        m_steps.size(),
        step.badgeText ? step.badgeText() : QString(),
        step.isNewFeature,
        step.isOptionalStep,
        step.titleText ? step.titleText() : QString(),
        step.bodyHtml ? step.bodyHtml() : QString(),
        step.tipHtml ? step.tipHtml() : QString(),
        step.nextButtonText ? step.nextButtonText() : QString(),
        m_collapsed);

    if (step.liveStatus) {
        m_card->setLiveStatus(step.liveStatus());
    } else {
        m_card->setLiveStatus({});
    }
    m_card->setChecklist(currentStepChecks(), canAdvanceCurrentStep());
    if (step.quickAction) {
        m_card->setQuickAction(step.quickAction());
    } else {
        m_card->setQuickAction({});
    }

    updateOverlayGeometry();
    positionCard(resetCardPos && !m_userDraggedCard);

    m_inLayoutSync = false;
    refreshGeometryAndStatus();

    m_overlay->raise();
    m_card->raise();

    emit stepChanged(m_currentStep, step.id);
}

void TutorialGuideController::scrollControlToTargets(const QVector<QWidget*>& targets)
{
    if (!m_controlScroll || !m_controlScroll->widget()) return;
    QWidget* container = m_controlScroll->widget();
    for (QWidget* w : targets) {
        if (w && w->isVisible() && container->isAncestorOf(w)) {
            m_controlScroll->ensureWidgetVisible(w, 0, 56);
            break;
        }
    }
}

void TutorialGuideController::updateOverlayGeometry()
{
    if (!m_mainWindow || !m_overlay) return;
    const int menuH = (m_mainWindow->menuBar() && m_mainWindow->menuBar()->isVisible())
        ? m_mainWindow->menuBar()->height()
        : 0;
    const QRect targetGeom(0, menuH, m_mainWindow->width(), qMax(100, m_mainWindow->height() - menuH));
    if (m_overlay->geometry() != targetGeom) {
        m_overlay->setGeometry(targetGeom);
    }
}

QRect TutorialGuideController::computeTargetHighlightRect(bool& hasTarget, bool& isInsideScroll) const
{
    hasTarget = false;
    isInsideScroll = false;
    if (!m_overlay || m_currentStep < 0 || m_currentStep >= m_steps.size()) return QRect();

    const TutorialStep& step = m_steps[m_currentStep];
    if (!step.targetWidgets) return QRect();

    const QVector<QWidget*> targets = step.targetWidgets();
    QRect combined;
    QWidget* scrollContainer = m_controlScroll ? m_controlScroll->widget() : nullptr;

    for (QWidget* w : targets) {
        if (!w || !w->isVisible() || w->width() <= 0 || w->height() <= 0) continue;
        const QPoint topLeft = mapTopLeftToOverlay(w, m_mainWindow, m_overlay);
        const QRect r(topLeft, w->size());
        combined = combined.isNull() ? r : combined.united(r);
        if (scrollContainer && scrollContainer->isAncestorOf(w)) {
            isInsideScroll = true;
        }
    }

    if (combined.isNull()) return QRect();

    combined = combined.adjusted(-6, -5, 6, 5);
    if (isInsideScroll && m_controlScroll && m_controlScroll->viewport()) {
        const QWidget* vp = m_controlScroll->viewport();
        const QRect vpRect(mapTopLeftToOverlay(vp, m_mainWindow, m_overlay), vp->size());
        combined = combined.intersected(vpRect.adjusted(-2, 0, 2, 0));
    }
    combined = combined.intersected(m_overlay->rect().adjusted(4, 4, -4, -4));
    hasTarget = combined.isValid() && combined.width() >= 12 && combined.height() >= 12;
    return combined;
}

QRect TutorialGuideController::computePreviewBrightRect() const
{
    if (!m_overlay || !m_previewPanel || !m_previewPanel->isVisible()) return QRect();
    if (m_currentStep < 0 || m_currentStep >= m_steps.size()) return QRect();
    const TutorialStep& step = m_steps[m_currentStep];
    if (!step.keepPreviewBright) return QRect();

    const QRect r(mapTopLeftToOverlay(m_previewPanel, m_mainWindow, m_overlay), m_previewPanel->size());
    return r.adjusted(-2, -2, 2, 2).intersected(m_overlay->rect().adjusted(4, 4, -4, -4));
}

void TutorialGuideController::positionCard(bool forceAutoPosition)
{
    if (!m_card || !m_overlay || m_currentStep < 0 || m_currentStep >= m_steps.size()) return;

    const QRect bounds = m_overlay->geometry();
    m_card->fitToBounds(bounds, m_collapsed);

    if (!forceAutoPosition || m_userDraggedCard) {
        clampCardToBounds();
        return;
    }

    const TutorialStep& step = m_steps[m_currentStep];
    const QSize cardSz = m_card->size();
    QPoint targetPos;

    if (step.dock == TutorialStep::DockHint::Center || !m_previewPanel || !m_previewPanel->isVisible()) {
        targetPos = QPoint(
            bounds.left() + (bounds.width() - cardSz.width()) / 2,
            bounds.top() + (bounds.height() - cardSz.height()) / 2);
    } else {
        // 停靠在左侧预览区底部/顶部，完全避开右侧参数面板与顶部预览工具条
        const QPoint previewTopLeft = m_previewPanel->mapTo(m_mainWindow, QPoint(0, 0));
        const QRect previewRect(previewTopLeft, m_previewPanel->size());
        const int x = previewRect.left() + 14;
        if (step.dock == TutorialStep::DockHint::PreviewTop) {
            targetPos = QPoint(x, previewRect.top() + 86);
        } else {
            targetPos = QPoint(x, previewRect.bottom() - cardSz.height() - 12);
        }
    }

    m_card->move(targetPos);
    clampCardToBounds();
}

void TutorialGuideController::clampCardToBounds()
{
    if (!m_card || !m_overlay) return;
    const QRect bounds = m_overlay->geometry();
    const int minX = bounds.left() + 4;
    const int minY = bounds.top() + 4;
    const int maxX = qMax(minX, bounds.right() - m_card->width() - 4);
    const int maxY = qMax(minY, bounds.bottom() - m_card->height() - 4);
    const QPoint p = m_card->pos();
    m_card->move(qBound(minX, p.x(), maxX), qBound(minY, p.y(), maxY));
}

void TutorialGuideController::refreshGeometryAndStatus()
{
    if (!m_active || m_inLayoutSync || !m_overlay || !m_card || m_currentStep < 0 || m_currentStep >= m_steps.size()) return;
    m_inLayoutSync = true;

    updateOverlayGeometry();

    const TutorialStep& step = m_steps[m_currentStep];
    bool hasTarget = false;
    bool isInsideScroll = false;
    const QRect targetRect = computeTargetHighlightRect(hasTarget, isInsideScroll);

    // 只要步骤开启 keepPreviewBright，就始终抠出完整预览区（含 2D/3D 渲染区），杜绝渲染区发灰
    QRect previewRect;
    if (hasTarget && step.keepPreviewBright) {
        previewRect = computePreviewBrightRect();
    }

    const QString callout = hasTarget
        ? AppLang::tr("当前关注区域", "Target Here")
        : QString();

    m_overlay->setSpotlight(targetRect, previewRect, hasTarget, step.isNewFeature, m_pulsePhase, callout);

    // 实时更新状态条、检测指标清单与快捷按钮（仅在文案变化时才更新 UI，避免抖动）
    const int prevCardH = m_card->sizeHint().height();
    if (step.liveStatus) {
        m_card->setLiveStatus(step.liveStatus());
    }
    const bool checklistChanged = m_card->setChecklist(currentStepChecks(), canAdvanceCurrentStep());
    if (step.quickAction) {
        m_card->setQuickAction(step.quickAction());
    }
    if (!m_collapsed && (checklistChanged || m_card->sizeHint().height() != prevCardH)) {
        positionCard(false);
    }
    m_inLayoutSync = false;
}

bool TutorialGuideController::eventFilter(QObject* watched, QEvent* event)
{
    if (m_active && !m_inLayoutSync && watched == m_mainWindow) {
        if (event->type() == QEvent::Resize) {
            m_inLayoutSync = true;
            updateOverlayGeometry();
            positionCard(!m_userDraggedCard);
            m_inLayoutSync = false;
            refreshGeometryAndStatus();
        }
    }
    return QObject::eventFilter(watched, event);
}
