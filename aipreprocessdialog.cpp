#include "aipreprocessdialog.h"
#include "applang.h"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>

// ============================================================================
// 1. 动态提示词生成器（根据当前 PCB 阻焊色 + 表面工艺实时生成）
// ============================================================================
namespace {

QString colorHex(const QColor& c) {
    return c.name(QColor::HexRgb).toUpper();
}

QString maskEnglishName(const QString& zhName) {
    if (zhName.contains(QStringLiteral("红"))) return QStringLiteral("scarlet red");
    if (zhName.contains(QStringLiteral("蓝"))) return QStringLiteral("cobalt blue");
    if (zhName.contains(QStringLiteral("黑"))) return QStringLiteral("matte charcoal black");
    if (zhName.contains(QStringLiteral("绿"))) return QStringLiteral("emerald PCB green");
    if (zhName.contains(QStringLiteral("白"))) return QStringLiteral("pure porcelain white");
    if (zhName.contains(QStringLiteral("黄"))) return QStringLiteral("amber yellow");
    if (zhName.contains(QStringLiteral("紫"))) return QStringLiteral("royal violet purple");
    return QStringLiteral("solder-mask color");
}

QString darkMaskEnglishName(const QString& zhName) {
    if (zhName.contains(QStringLiteral("红"))) return QStringLiteral("deep dark maroon");
    if (zhName.contains(QStringLiteral("蓝"))) return QStringLiteral("deep dark navy blue");
    if (zhName.contains(QStringLiteral("黑"))) return QStringLiteral("deep pitch black");
    if (zhName.contains(QStringLiteral("绿"))) return QStringLiteral("deep dark forest green");
    if (zhName.contains(QStringLiteral("白"))) return QStringLiteral("cool light-gray substrate white");
    if (zhName.contains(QStringLiteral("黄"))) return QStringLiteral("deep dark ochre brown");
    if (zhName.contains(QStringLiteral("紫"))) return QStringLiteral("deep dark plum purple");
    return QStringLiteral("deep dark solder-mask tone");
}

QString finishEnglishName(const QString& finishName) {
    if (finishName.contains(QStringLiteral("喷锡")) || finishName.contains(QStringLiteral("HASL"), Qt::CaseInsensitive))
        return QStringLiteral("flat solid cool HASL tin-silver");
    if (finishName.contains(QStringLiteral("OSP")) || finishName.contains(QStringLiteral("玫瑰金")))
        return QStringLiteral("flat solid OSP rose-gold copper");
    return QStringLiteral("flat solid warm ENIG gold");
}

QString finishShortTag(const QString& finishName) {
    if (finishName.contains(QStringLiteral("喷锡")) || finishName.contains(QStringLiteral("HASL"), Qt::CaseInsensitive))
        return QStringLiteral("HASL Silver");
    if (finishName.contains(QStringLiteral("OSP")) || finishName.contains(QStringLiteral("玫瑰金")))
        return QStringLiteral("OSP Rose Gold");
    return QStringLiteral("ENIG Gold");
}

QString silkEnglishName(bool isWhiteMask) {
    return isWhiteMask ? QStringLiteral("pure opaque jet black silkscreen")
                       : QStringLiteral("pure opaque white silkscreen");
}

} // namespace

QString AiPreprocessDialog::buildPrompt(const AiPreprocessBoardPalette& p, AiPromptStyle style) {
    const QString hexDark = colorHex(p.darkMask);
    const QString hexLight = colorHex(p.lightMask);
    const QString hexMetal = colorHex(p.metalColor);
    const QString hexSilk = colorHex(p.silkColor);

    const QString darkName = darkMaskEnglishName(p.maskColorName);
    const QString lightName = maskEnglishName(p.maskColorName);
    const QString metalName = finishEnglishName(p.finishTypeName);
    const QString metalTag = finishShortTag(p.finishTypeName);
    const QString silkName = silkEnglishName(p.isWhiteMask);

    if (style == AiPromptStyle::FlatFourColor) {
        return QStringLiteral(
            "A full-bleed, edge-to-edge flat 2D graphic art illustration in a bold 4-color screenprint and vector poster aesthetic, "
            "transforming the uploaded source image into a crisp high-contrast PCB artwork style. "
            "Completely borderless and edge-to-edge, filling the entire canvas with zero frames, zero margins, and zero ornamental borders.\n\n"
            "Color Palette (Strictly 4 Flat Solid Spot Colors Only):\n"
            "1. %1 (%2): For the dark background base, deep shadows, recessed silhouettes, and crisp dark line art.\n"
            "2. %3 (%4): For mid-tone illuminated surfaces, primary garments/objects, and secondary graphic accents.\n"
            "3. %5 (%6 — %7): For featured metallic highlights, hair/trim accents, jewelry, key focal details, and delicate decorative line accents.\n"
            "4. %8 (%9): For skin/brightest highlights, high-contrast focal lighting, sky gaps, and crisp silkscreen accents.\n\n"
            "Strict Rendering Rules:\n"
            "- Pure flat unblended color blocks with razor-sharp hard edges, like clean vector art or flat spot-color silkscreen printing.\n"
            "- Strictly zero gradients, zero soft shading, zero metallic gloss reflections, zero 3D lighting, and zero photographic textures.\n"
            "- Keep the exact subject, pose, composition, and recognizable facial expression from the uploaded image, simplified into bold clean cel-style graphic shapes only.\n"
            "- Do NOT add any extra text, watermarks, borders, or circuit traces unless already part of the original image."
        ).arg(darkName, hexDark, lightName, hexLight, metalName, hexMetal, metalTag, silkName, hexSilk);
    }

    // 实验版：轮廓清晰 + 阻焊-丝印之间保留平滑渐变（兼容网点灰度调节）+ 金属区独立纯平专色标注
    return QStringLiteral(
        "A full-bleed, edge-to-edge 2D graphic illustration transforming the uploaded source image into a halftone-ready PCB artwork style. "
        "Completely borderless and edge-to-edge, filling the entire canvas with zero frames, zero margins, and zero ornamental borders.\n\n"
        "Dual-Zone Color Architecture (CRITICAL — Follow Strictly):\n"
        "Zone A — Continuous Tonal Gradient Region (Solder Mask to Silkscreen ONLY, for halftone dot rendering):\n"
        "- Use ONLY a clean, smooth monochrome-like tonal ramp transitioning between:\n"
        "  * Deep shadow tone: %1 (%2)\n"
        "  * Mid-tone base: %3 (%4)\n"
        "  * Bright highlight tone: %5 (%6)\n"
        "- Within Zone A, preserve smooth, well-structured light-to-dark shading gradients across skin, clothing, and background so halftone screening can reproduce rich tonal depth.\n"
        "- Maintain razor-sharp, crisp, clean contour line art and clear region boundaries throughout.\n\n"
        "Zone B — Strictly Isolated Metallic Spot-Color Region (%7: %8):\n"
        "- Reserve %9 (%8) EXCLUSIVELY for designated metallic elements (e.g., hair/accessories, trim, emblems, weapons, or key focal metallic accents).\n"
        "- CRITICAL ISOLATION RULE: Every metallic area in Zone B MUST be rendered as 100% pure flat solid %8 with razor-sharp hard edges — "
        "STRICTLY ZERO gradients, ZERO soft anti-aliased blending, ZERO glow/halo, and ZERO mixing between %8 and Zone A colors.\n"
        "- Treat Zone B as an independent flat spot-color mask layer cleanly separated from the shaded Zone A regions.\n\n"
        "Subject & Fidelity:\n"
        "- Faithfully preserve the subject, pose, composition, and crisp facial features of the uploaded image.\n"
        "- No photographic noise, no 3D glossy reflections, no rainbow hues outside the specified palette, and no watermarks or frames."
    ).arg(darkName, hexDark, lightName, hexLight, silkName, hexSilk, metalTag, hexMetal, metalName);
}

QString AiPreprocessDialog::platformUrl(AiPlatform platform, const QString& promptForUrl) {
    switch (platform) {
    case AiPlatform::Doubao:
        return QStringLiteral("https://www.doubao.com/chat/");
    case AiPlatform::Gemini:
        return QStringLiteral("https://gemini.google.com/app");
    case AiPlatform::ChatGPT:
        if (!promptForUrl.isEmpty() && promptForUrl.size() < 1800) {
            return QStringLiteral("https://chatgpt.com/?q=") + QString::fromUtf8(QUrl::toPercentEncoding(promptForUrl));
        }
        return QStringLiteral("https://chatgpt.com/");
    }
    return QStringLiteral("https://www.doubao.com/chat/");
}

QString AiPreprocessDialog::platformDisplayName(AiPlatform platform) {
    switch (platform) {
    case AiPlatform::Doubao: return AppLang::tr("豆包 (Doubao)", "Doubao");
    case AiPlatform::Gemini: return QStringLiteral("Gemini");
    case AiPlatform::ChatGPT: return QStringLiteral("ChatGPT (GPT)");
    }
    return QStringLiteral("Doubao");
}

// ============================================================================
// 2. 风险提示与参数配置弹窗（每次触发 AI 预处理先弹出）
// ============================================================================
class AiPreprocessConfigDialog : public QDialog {
    Q_OBJECT
public:
    AiPreprocessConfigDialog(const AiPreprocessBoardPalette& palette,
                             const QImage& initImage,
                             AiPlatform initPlatform,
                             AiPromptStyle initStyle,
                             QWidget* parent = nullptr)
        : QDialog(parent), m_palette(palette), m_sourceImage(initImage) {
        setWindowTitle(AppLang::tr("AI 自动预处理 — 提示词配置与注意事项",
                                   "AI Auto-Preprocess — Prompt & Risk Notice"));
        resize(780, 720);
        setMinimumSize(640, 560);

        QVBoxLayout* root = new QVBoxLayout(this);
        root->setSpacing(10);

        // 1. 风险与效果说明提示框
        QFrame* warnBox = new QFrame(this);
        warnBox->setStyleSheet(QStringLiteral(
            "QFrame { background: rgba(245, 158, 11, 0.14); border: 1px solid #f59e0b; border-radius: 6px; padding: 8px; }"));
        QVBoxLayout* wl = new QVBoxLayout(warnBox);
        wl->setContentsMargins(10, 8, 10, 8);
        wl->setSpacing(4);
        QLabel* warnTitle = new QLabel(AppLang::tr(
            "⚠ 重要提示：使用 AI 预处理前的注意事项",
            "⚠ Important Notice Before Using AI Preprocessing"), warnBox);
        warnTitle->setStyleSheet(QStringLiteral("font-weight: 700; color: #fbbf24; font-size: 13px; border: none; background: transparent; padding: 0;"));
        QLabel* warnBody = new QLabel(AppLang::tr(
            "1. AI 重绘会丢失原图的部分原始细节、笔触或构图微差。\n"
            "2. 若选择「经典 4 色平涂版」，画面被离散化为 4 个纯平色块，可能会导致本软件的线性阈值平滑调节功能基本不生效。\n"
            "3. 若希望继续使用本软件的「网点灰度调节」，推荐选择下方的「网点兼容渐变版（实验）」：轮廓清晰，阻焊↔丝印保留渐变，仅沉金/喷锡/OSP 金属区域独立纯平标注。",
            "1. AI re-rendering will lose some fine original details and brush textures.\n"
            "2. In 'Classic 4-Color Flat' mode, colors are quantized into 4 flat blocks, which may make PCB_lightgraph's linear threshold adjustments ineffective.\n"
            "3. To stay compatible with halftone mesh tuning, try 'Halftone-Compatible Gradient (Experimental)': crisp outlines, smooth solder-mask-to-silkscreen gradients, with metal (ENIG/HASL/OSP) strictly isolated as a flat spot color."),
            warnBox);
        warnBody->setWordWrap(true);
        warnBody->setStyleSheet(QStringLiteral("font-size: 12px; border: none; background: transparent; padding: 0;"));
        wl->addWidget(warnTitle);
        wl->addWidget(warnBody);
        root->addWidget(warnBox);

        // 2. 当前板子配色色卡
        QGroupBox* palGroup = new QGroupBox(AppLang::tr("当前工程配色（将自动写入提示词）",
                                                        "Current Board Palette (Auto-injected into Prompt)"), this);
        QHBoxLayout* palLayout = new QHBoxLayout(palGroup);
        auto addSwatch = [&](const QString& label, const QColor& col) {
            QWidget* chip = new QWidget(palGroup);
            QHBoxLayout* cl = new QHBoxLayout(chip);
            cl->setContentsMargins(4, 2, 4, 2);
            cl->setSpacing(6);
            QLabel* box = new QLabel(chip);
            box->setFixedSize(18, 18);
            box->setStyleSheet(QStringLiteral("background: %1; border: 1px solid #64748b; border-radius: 3px;").arg(colorHex(col)));
            QLabel* txt = new QLabel(QStringLiteral("%1 (%2)").arg(label, colorHex(col)), chip);
            txt->setStyleSheet(QStringLiteral("font-size: 11.5px;"));
            cl->addWidget(box);
            cl->addWidget(txt);
            palLayout->addWidget(chip);
        };
        addSwatch(AppLang::tr("深阻焊", "Dark Mask"), palette.darkMask);
        addSwatch(AppLang::tr("浅阻焊", "Light Mask"), palette.lightMask);
        addSwatch(finishShortTag(palette.finishTypeName), palette.metalColor);
        addSwatch(AppLang::tr("丝印", "Silkscreen"), palette.silkColor);
        palLayout->addStretch();
        root->addWidget(palGroup);

        // 2.5 原图预览与切换
        QGroupBox* imgGroup = new QGroupBox(AppLang::tr("待处理的原图（供一键复制粘贴到浏览器）",
                                                        "Source Image (for Copy & Paste into Browser)"), this);
        QHBoxLayout* imgLayout = new QHBoxLayout(imgGroup);
        m_imgThumb = new QLabel(imgGroup);
        m_imgThumb->setFixedSize(56, 56);
        m_imgThumb->setAlignment(Qt::AlignCenter);
        m_imgThumb->setStyleSheet(QStringLiteral("border: 1px solid #475569; border-radius: 4px; background: #0f172a;"));
        m_imgInfo = new QLabel(imgGroup);
        m_imgInfo->setWordWrap(true);
        QPushButton* btnPickImg = new QPushButton(AppLang::tr("选择/更换原图...", "Choose Image..."), imgGroup);
        auto refreshImgPreview = [this]() {
            if (!m_sourceImage.isNull()) {
                m_imgThumb->setPixmap(QPixmap::fromImage(m_sourceImage).scaled(52, 52, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                m_imgInfo->setText(AppLang::tr("已就绪（%1 × %2 px）：在系统浏览器打开 AI 页面后，点助手小窗「② 复制原图」再 Ctrl+V 粘贴即可。",
                                               "Ready (%1 × %2 px): click '2. Copy Image' in the helper window and press Ctrl+V in your browser.")
                                       .arg(m_sourceImage.width()).arg(m_sourceImage.height()));
            } else {
                m_imgThumb->setPixmap(QPixmap());
                m_imgThumb->setText(AppLang::tr("无图", "None"));
                m_imgInfo->setText(AppLang::tr("尚未选择原图，可点右侧选择一张图片，或在浏览器里直接手动上传。",
                                               "No source image selected. Choose one on the right or upload manually in your browser."));
            }
        };
        connect(btnPickImg, &QPushButton::clicked, this, [this, refreshImgPreview]() {
            const QString path = QFileDialog::getOpenFileName(
                this, AppLang::tr("选择要交给 AI 预处理的图片", "Select Image for AI Preprocessing"),
                QString(), QStringLiteral("Images (*.png *.jpg *.jpeg *.webp *.bmp);;All Files (*.*)"));
            if (path.isEmpty()) return;
            QImage loaded(path);
            if (!loaded.isNull()) {
                m_sourceImage = loaded;
                refreshImgPreview();
            }
        });
        refreshImgPreview();
        imgLayout->addWidget(m_imgThumb);
        imgLayout->addWidget(m_imgInfo, 1);
        imgLayout->addWidget(btnPickImg);
        root->addWidget(imgGroup);

        // 3. AI 平台选择（默认豆包）
        QGroupBox* platGroup = new QGroupBox(AppLang::tr("选择 AI 平台（将使用系统默认浏览器打开）",
                                                         "Select AI Platform (Opens in System Browser)"), this);
        QHBoxLayout* platLayout = new QHBoxLayout(platGroup);
        m_radioDoubao = new QRadioButton(AppLang::tr("豆包 Doubao（默认）", "Doubao (Default)"), platGroup);
        m_radioGemini = new QRadioButton(QStringLiteral("Gemini"), platGroup);
        m_radioGpt = new QRadioButton(QStringLiteral("ChatGPT (GPT)"), platGroup);
        platLayout->addWidget(m_radioDoubao);
        platLayout->addWidget(m_radioGemini);
        platLayout->addWidget(m_radioGpt);
        platLayout->addStretch();
        if (initPlatform == AiPlatform::Gemini) m_radioGemini->setChecked(true);
        else if (initPlatform == AiPlatform::ChatGPT) m_radioGpt->setChecked(true);
        else m_radioDoubao->setChecked(true);
        root->addWidget(platGroup);

        // 4. 提示词模式选择
        QGroupBox* styleGroup = new QGroupBox(AppLang::tr("提示词生成模式", "Prompt Mode"), this);
        QVBoxLayout* styleLayout = new QVBoxLayout(styleGroup);
        m_radioFlat = new QRadioButton(AppLang::tr(
            "经典 4 色平涂版（纯平色块 · 零渐变 · 极简海报风）",
            "Classic 4-Color Flat (Pure solid spot colors · zero gradients)"), styleGroup);
        m_radioHalftone = new QRadioButton(AppLang::tr(
            "网点兼容渐变版（实验：轮廓清晰 · 阻焊↔丝印渐变 · 沉金/喷锡/OSP 独立纯平标注）",
            "Halftone-Compatible Gradient (Experimental: crisp outlines · mask-to-silk gradient · isolated flat metal)"), styleGroup);
        styleLayout->addWidget(m_radioFlat);
        styleLayout->addWidget(m_radioHalftone);
        if (initStyle == AiPromptStyle::HalftoneGradient) m_radioHalftone->setChecked(true);
        else m_radioFlat->setChecked(true);
        root->addWidget(styleGroup);

        // 5. 自动生成的提示词预览与微调
        QLabel* promptLbl = new QLabel(AppLang::tr("自动生成的提示词（可按需微调）：", "Auto-generated Prompt (editable):"), this);
        root->addWidget(promptLbl);
        m_promptEdit = new QPlainTextEdit(this);
        m_promptEdit->setMinimumHeight(165);
        root->addWidget(m_promptEdit, 1);

        auto refreshPrompt = [this]() {
            m_promptEdit->setPlainText(AiPreprocessDialog::buildPrompt(m_palette, selectedStyle()));
        };
        connect(m_radioFlat, &QRadioButton::toggled, this, [refreshPrompt](bool on) { if (on) refreshPrompt(); });
        connect(m_radioHalftone, &QRadioButton::toggled, this, [refreshPrompt](bool on) { if (on) refreshPrompt(); });
        refreshPrompt();

        // 6. 底部按钮
        QHBoxLayout* btnRow = new QHBoxLayout;
        QPushButton* btnCopy = new QPushButton(AppLang::tr("仅复制提示词", "Copy Prompt Only"), this);
        connect(btnCopy, &QPushButton::clicked, this, [this]() {
            QApplication::clipboard()->setText(m_promptEdit->toPlainText());
        });
        QPushButton* btnCancel = new QPushButton(AppLang::tr("取消", "Cancel"), this);
        connect(btnCancel, &QPushButton::clicked, this, &QDialog::reject);
        QPushButton* btnOk = new QPushButton(AppLang::tr("我已了解，复制提示词并在系统浏览器打开",
                                                         "I Understand — Copy Prompt & Open in System Browser"), this);
        btnOk->setDefault(true);
        connect(btnOk, &QPushButton::clicked, this, &QDialog::accept);

        btnRow->addWidget(btnCopy);
        btnRow->addStretch();
        btnRow->addWidget(btnCancel);
        btnRow->addWidget(btnOk);
        root->addLayout(btnRow);
    }

    AiPlatform selectedPlatform() const {
        if (m_radioGemini && m_radioGemini->isChecked()) return AiPlatform::Gemini;
        if (m_radioGpt && m_radioGpt->isChecked()) return AiPlatform::ChatGPT;
        return AiPlatform::Doubao;
    }

    AiPromptStyle selectedStyle() const {
        return (m_radioHalftone && m_radioHalftone->isChecked())
            ? AiPromptStyle::HalftoneGradient
            : AiPromptStyle::FlatFourColor;
    }

    QString promptText() const {
        return m_promptEdit ? m_promptEdit->toPlainText().trimmed() : QString();
    }

    QImage sourceImage() const { return m_sourceImage; }

private:
    AiPreprocessBoardPalette m_palette;
    QImage m_sourceImage;
    QLabel* m_imgThumb = nullptr;
    QLabel* m_imgInfo = nullptr;
    QRadioButton* m_radioDoubao = nullptr;
    QRadioButton* m_radioGemini = nullptr;
    QRadioButton* m_radioGpt = nullptr;
    QRadioButton* m_radioFlat = nullptr;
    QRadioButton* m_radioHalftone = nullptr;
    QPlainTextEdit* m_promptEdit = nullptr;
};

// ============================================================================
// 3. AiPreprocessDialog：精简剪贴板/导回助手小窗（配合系统默认浏览器使用）
// ============================================================================
AiPreprocessDialog::AiPreprocessDialog(QWidget* parent)
    : QDialog(parent, Qt::Window | Qt::WindowCloseButtonHint) {
    resize(660, 420);
    setMinimumSize(540, 340);

    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(10);

    m_guideLabel = new QLabel(this);
    m_guideLabel->setWordWrap(true);
    m_guideLabel->setStyleSheet(QStringLiteral(
        "background: rgba(59, 130, 246, 0.14); border: 1px solid rgba(59, 130, 246, 0.35); "
        "border-radius: 6px; padding: 8px 10px; font-size: 12.5px;"));
    root->addWidget(m_guideLabel);

    QHBoxLayout* actionRow = new QHBoxLayout;
    actionRow->setSpacing(8);

    m_comboPlatform = new QComboBox(this);
    m_comboPlatform->addItem(QStringLiteral("豆包 (Doubao)"), int(AiPlatform::Doubao));
    m_comboPlatform->addItem(QStringLiteral("Gemini"), int(AiPlatform::Gemini));
    m_comboPlatform->addItem(QStringLiteral("ChatGPT (GPT)"), int(AiPlatform::ChatGPT));
    connect(m_comboPlatform, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx < 0) return;
        m_platform = static_cast<AiPlatform>(m_comboPlatform->itemData(idx).toInt());
    });

    m_btnOpenBrowser = new QPushButton(this);
    connect(m_btnOpenBrowser, &QPushButton::clicked, this, &AiPreprocessDialog::openCurrentPlatformInSystemBrowser);

    m_btnCopyPrompt = new QPushButton(this);
    connect(m_btnCopyPrompt, &QPushButton::clicked, this, &AiPreprocessDialog::copyPromptToClipboard);

    m_btnCopyImage = new QPushButton(this);
    connect(m_btnCopyImage, &QPushButton::clicked, this, &AiPreprocessDialog::copySourceImageToClipboard);

    actionRow->addWidget(m_comboPlatform);
    actionRow->addWidget(m_btnOpenBrowser);
    actionRow->addStretch();
    actionRow->addWidget(m_btnCopyPrompt);
    actionRow->addWidget(m_btnCopyImage);
    root->addLayout(actionRow);

    m_promptView = new QPlainTextEdit(this);
    m_promptView->setReadOnly(true);
    root->addWidget(m_promptView, 1);

    QHBoxLayout* bottomRow = new QHBoxLayout;
    m_statusLabel = new QLabel(this);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #9aa4b2; font-size: 12px;"));
    m_btnImportFile = new QPushButton(this);
    m_btnImportFile->setProperty("accent", true);
    connect(m_btnImportFile, &QPushButton::clicked, this, &AiPreprocessDialog::pickAndImportDownloadedImage);

    bottomRow->addWidget(m_statusLabel, 1);
    bottomRow->addWidget(m_btnImportFile);
    root->addLayout(bottomRow);

    retranslateUi();
}

bool AiPreprocessDialog::openWithBoardPalette(const AiPreprocessBoardPalette& palette,
                                              const QImage& sourceImage,
                                              QWidget* modalParent) {
    m_palette = palette;
    const QImage initImg = !sourceImage.isNull() ? sourceImage : m_sourceImage;
    AiPreprocessConfigDialog cfg(palette, initImg, m_platform, m_style, modalParent ? modalParent : parentWidget());
    if (cfg.exec() != QDialog::Accepted) return false;

    m_platform = cfg.selectedPlatform();
    m_style = cfg.selectedStyle();
    m_currentPrompt = cfg.promptText();
    m_sourceImage = cfg.sourceImage();

    if (m_comboPlatform) {
        QSignalBlocker b(m_comboPlatform);
        m_comboPlatform->setCurrentIndex(int(m_platform));
    }
    if (m_promptView) {
        m_promptView->setPlainText(m_currentPrompt);
    }

    // 直接使用系统默认浏览器打开，同时复制提示词并展示精简助手小窗
    openCurrentPlatformInSystemBrowser();
    show();
    raise();
    activateWindow();
    return true;
}

void AiPreprocessDialog::openCurrentPlatformInSystemBrowser() {
    copyPromptToClipboard();
    const QString url = platformUrl(m_platform, m_currentPrompt);
    QDesktopServices::openUrl(QUrl(url));
    if (m_statusLabel) {
        m_statusLabel->setText(AppLang::tr(
            "已在系统浏览器打开 %1，提示词已复制到剪贴板。",
            "Opened %1 in your system browser and copied prompt to clipboard.")
            .arg(platformDisplayName(m_platform)));
    }
}

void AiPreprocessDialog::copyPromptToClipboard() {
    if (!m_currentPrompt.isEmpty()) {
        QApplication::clipboard()->setText(m_currentPrompt);
        if (m_statusLabel) {
            m_statusLabel->setText(AppLang::tr(
                "提示词已复制到剪贴板，请在浏览器 AI 输入框按 Ctrl+V 粘贴。",
                "Prompt copied — press Ctrl+V in your browser's AI chat input."));
        }
    }
}

void AiPreprocessDialog::copySourceImageToClipboard() {
    if (m_sourceImage.isNull()) {
        if (m_statusLabel) {
            m_statusLabel->setText(AppLang::tr(
                "当前未选择原图，请直接在浏览器里手动上传图片。",
                "No source image loaded. Please upload your image directly in the browser."));
        }
        return;
    }
    QApplication::clipboard()->setImage(m_sourceImage);
    if (m_statusLabel) {
        m_statusLabel->setText(AppLang::tr(
            "原图已复制到剪贴板！请切换到浏览器 AI 输入框按 Ctrl+V 粘贴图片。",
            "Source image copied! Switch to your browser and press Ctrl+V to attach."));
    }
}

void AiPreprocessDialog::pickAndImportDownloadedImage() {
    const QString dlDir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    const QString path = QFileDialog::getOpenFileName(
        this,
        AppLang::tr("选择 AI 生成并下载的图片", "Select AI-Generated Downloaded Image"),
        dlDir,
        QStringLiteral("Images (*.png *.jpg *.jpeg *.webp *.bmp);;All Files (*.*)"));
    if (path.isEmpty()) return;
    hide();
    emit importDownloadedImageRequested(path);
}

void AiPreprocessDialog::retranslateUi() {
    setWindowTitle(AppLang::tr("AI 自动预处理助手 — PCB_lightgraph", "AI Auto-Preprocess Assistant — PCB_lightgraph"));
    if (m_btnOpenBrowser) m_btnOpenBrowser->setText(AppLang::tr("在系统浏览器打开", "Open in Browser"));
    if (m_btnCopyPrompt) m_btnCopyPrompt->setText(AppLang::tr("① 复制提示词", "1. Copy Prompt"));
    if (m_btnCopyImage) m_btnCopyImage->setText(AppLang::tr("② 复制原图", "2. Copy Image"));
    if (m_btnImportFile) m_btnImportFile->setText(AppLang::tr("③ 导入下载的图片...", "3. Import Downloaded Image..."));
    if (m_guideLabel) {
        m_guideLabel->setText(AppLang::tr(
            "已通过系统默认浏览器打开 AI 页面：\n"
            "① 提示词已自动复制到剪贴板，切到浏览器按 Ctrl+V 粘贴提示词；\n"
            "② 点「② 复制原图」再切到浏览器按 Ctrl+V 粘贴原图（或手动上传）；\n"
            "③ AI 生成完成后下载图片，再点右下角「③ 导入下载的图片...」载入 PCB_lightgraph。",
            "AI page opened in your system browser:\n"
            "1. Prompt is copied — switch to browser and press Ctrl+V;\n"
            "2. Click '2. Copy Image' and press Ctrl+V in browser (or upload manually);\n"
            "3. Download the generated image, then click '3. Import Downloaded Image...' below."));
    }
}

void AiPreprocessDialog::closeEvent(QCloseEvent* event) {
    hide();
    event->ignore();
}

#include "aipreprocessdialog.moc"
