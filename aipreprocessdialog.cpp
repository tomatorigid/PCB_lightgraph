#include "aipreprocessdialog.h"
#include "applang.h"
#include "imageprocessor.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeySequence>
#include <QLabel>
#include <QMimeData>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QShortcut>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

// ============================================================================
// 1. 动态提示词生成器（根据当前 PCB 阻焊色 + 表面工艺实时生成）
// ============================================================================
namespace {

QString colorHex(const QColor& c) {
    return c.name(QColor::HexRgb).toUpper();
}

QString maskEnglishName(const QString& zhName) {
    if (zhName.contains(QStringLiteral("红"))) return QStringLiteral("bright vivid scarlet red");
    if (zhName.contains(QStringLiteral("蓝"))) return QStringLiteral("vivid cobalt blue");
    if (zhName.contains(QStringLiteral("黑"))) return QStringLiteral("matte charcoal gray");
    if (zhName.contains(QStringLiteral("绿"))) return QStringLiteral("vivid emerald green");
    if (zhName.contains(QStringLiteral("白"))) return QStringLiteral("pure porcelain white");
    if (zhName.contains(QStringLiteral("黄"))) return QStringLiteral("vivid amber yellow");
    if (zhName.contains(QStringLiteral("紫"))) return QStringLiteral("vivid royal violet purple");
    return QStringLiteral("vivid mid-tone color");
}

QString darkMaskEnglishName(const QString& zhName) {
    if (zhName.contains(QStringLiteral("红"))) return QStringLiteral("deep dark maroon");
    if (zhName.contains(QStringLiteral("蓝"))) return QStringLiteral("deep dark navy blue");
    if (zhName.contains(QStringLiteral("黑"))) return QStringLiteral("deep pitch black");
    if (zhName.contains(QStringLiteral("绿"))) return QStringLiteral("deep dark forest green");
    if (zhName.contains(QStringLiteral("白"))) return QStringLiteral("cool light-gray");
    if (zhName.contains(QStringLiteral("黄"))) return QStringLiteral("deep dark ochre brown");
    if (zhName.contains(QStringLiteral("紫"))) return QStringLiteral("deep dark plum purple");
    return QStringLiteral("deep dark base tone");
}

QString finishEnglishName(const QString& finishName) {
    if (finishName.contains(QStringLiteral("喷锡")) || finishName.contains(QStringLiteral("HASL"), Qt::CaseInsensitive))
        return QStringLiteral("flat solid cool silver-gray");
    if (finishName.contains(QStringLiteral("OSP")) || finishName.contains(QStringLiteral("玫瑰金")))
        return QStringLiteral("flat solid warm rose-gold");
    return QStringLiteral("flat solid warm gold");
}

QString finishShortTag(const QString& finishName) {
    if (finishName.contains(QStringLiteral("喷锡")) || finishName.contains(QStringLiteral("HASL"), Qt::CaseInsensitive))
        return QStringLiteral("HASL Silver");
    if (finishName.contains(QStringLiteral("OSP")) || finishName.contains(QStringLiteral("玫瑰金")))
        return QStringLiteral("OSP Rose Gold");
    return QStringLiteral("ENIG Gold");
}

QString silkEnglishName(bool isWhiteMask) {
    return isWhiteMask ? QStringLiteral("pure opaque jet black")
                       : QStringLiteral("pure opaque white");
}

QString bareColorEnglishName(const QColor& c) {
    int h = 0, s = 0, v = 0;
    c.getHsv(&h, &s, &v);
    if (s < 30) return QStringLiteral("flat solid warm light-gray");
    if (h >= 68 && h <= 165) return QStringLiteral("flat solid pale sage-green");
    if (h >= 35 && h < 68) return QStringLiteral("flat solid warm olive-ochre");
    return QStringLiteral("flat solid warm sand-ochre");
}

} // namespace

AiPreprocessBoardPalette AiPreprocessDialog::paletteFromKeys(const QString& maskColorName, const QString& finishTypeName) {
    const QString maskName = maskColorName.isEmpty() ? QStringLiteral("蓝色") : maskColorName;
    const QString finishName = finishTypeName.isEmpty() ? QStringLiteral("沉金 (金黄色)") : finishTypeName;
    const bool isWhiteMask = (maskName == QStringLiteral("白色"));

    QRgb lut[32] = {};
    ImageProcessor::buildCompositeLut(lut, maskName, finishName, isWhiteMask);

    AiPreprocessBoardPalette p;
    p.maskColorName = maskName;
    p.finishTypeName = finishName;
    p.isWhiteMask = isWhiteMask;
    p.darkMask = QColor::fromRgb(lut[0]);
    p.lightMask = QColor::fromRgb(lut[2]);
    p.metalColor = QColor::fromRgb(lut[16]);
    p.silkColor = QColor::fromRgb(lut[1]);
    p.bareSubstrateColor = ImageProcessor::getBareSubstrateColor();
    return p;
}

AiPreprocessBoardPalette AiPreprocessDialog::detectPaletteFromImage(const QImage& image,
                                                                    const AiPreprocessBoardPalette& fallback) {
    if (image.isNull() || image.width() <= 0 || image.height() <= 0) {
        return fallback;
    }

    // 缩放到 <=128px 快速统计主色相与明暗分布，毫秒级完成
    const QImage small = image.scaled(128, 128, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                              .convertToFormat(QImage::Format_RGBA8888);

    double scoreRed = 0.0, scoreBlue = 0.0, scoreGreen = 0.0;
    double scoreYellow = 0.0, scorePurple = 0.0, scoreBlack = 0.0, scoreWhite = 0.0;
    double warmGoldScore = 0.0, roseOspScore = 0.0, coolSilverScore = 0.0;

    for (int y = 0; y < small.height(); ++y) {
        const uchar* row = small.constScanLine(y);
        for (int x = 0; x < small.width(); ++x) {
            const int r = row[x * 4 + 0];
            const int g = row[x * 4 + 1];
            const int b = row[x * 4 + 2];
            const int a = row[x * 4 + 3];
            if (a < 32) continue;

            int h = 0, s = 0, v = 0;
            QColor(r, g, b).getHsv(&h, &s, &v);

            // 金属工艺特征统计（亮/中高饱和暖金 vs 玫瑰粉铜 vs 冷银灰）
            if (v >= 115 && s >= 45 && h >= 22 && h <= 56) {
                warmGoldScore += (s / 255.0) * (v / 255.0);
            } else if (v >= 145 && s >= 28 && s <= 150 && (h <= 22 || h >= 335)) {
                roseOspScore += (v / 255.0) * 0.75;
            } else if (v >= 140 && s < 45) {
                coolSilverScore += (v / 255.0) * 0.35;
            } else if (v >= 120 && s >= 45 && h >= 180 && h <= 255) {
                coolSilverScore += (s / 255.0) * 0.45;
            }

            // 阻焊主色投票
            if (s < 38) {
                if (v < 68) scoreBlack += 0.9;
                else if (v > 205) scoreWhite += 0.65;
                else scoreBlack += 0.2;
                continue;
            }

            const double w = (0.35 + 0.65 * (s / 255.0)) * (0.3 + 0.7 * (v / 255.0));
            if (h <= 22 || h >= 332) {
                scoreRed += w * 1.15;
            } else if (h <= 36) {
                // 橙红/琥珀同时偏向红与黄
                scoreRed += w * 0.65;
                scoreYellow += w * 0.55;
            } else if (h <= 68) {
                scoreYellow += w;
            } else if (h <= 165) {
                scoreGreen += w * 1.05;
            } else if (h <= 258) {
                scoreBlue += w * 1.05;
            } else {
                scorePurple += w * 1.05;
            }
        }
    }

    struct MaskCandidate { const char* key; double score; };
    const MaskCandidate cands[] = {
        {"红色", scoreRed},
        {"蓝色", scoreBlue},
        {"黑色", scoreBlack},
        {"绿色", scoreGreen},
        {"白色", scoreWhite},
        {"黄色", scoreYellow},
        {"紫色", scorePurple}
    };
    QString bestMask = fallback.maskColorName.isEmpty() ? QStringLiteral("蓝色") : fallback.maskColorName;
    double bestScore = -1.0;
    for (const auto& c : cands) {
        if (c.score > bestScore) {
            bestScore = c.score;
            bestMask = QString::fromUtf8(c.key);
        }
    }

    // 表面工艺推荐：暖金明显选沉金，玫瑰/浅粉暖调且非强金选 OSP，冷色主导且缺暖金选喷锡
    QString bestFinish = QStringLiteral("沉金 (金黄色)");
    if (coolSilverScore > warmGoldScore * 1.45 && coolSilverScore > roseOspScore * 1.25
        && (bestMask == QStringLiteral("蓝色") || bestMask == QStringLiteral("黑色") || bestMask == QStringLiteral("紫色"))) {
        bestFinish = QStringLiteral("喷锡 (银色)");
    } else if (roseOspScore > warmGoldScore * 1.35 && roseOspScore > coolSilverScore) {
        bestFinish = QStringLiteral("OSP (玫瑰金)");
    }

    return paletteFromKeys(bestMask, bestFinish);
}

QString AiPreprocessDialog::buildPrompt(const AiPreprocessBoardPalette& p, AiPromptStyle style,
                                        AiPaletteMode paletteMode, bool includeBareSubstrate) {
    const QColor bareCol = p.bareSubstrateColor.isValid() ? p.bareSubstrateColor : ImageProcessor::getBareSubstrateColor();
    const QString hexBare = colorHex(bareCol);
    const QString bareName = bareColorEnglishName(bareCol);

    // 注意：提示词中刻意避免出现 "PCB" / "circuit" / "solder mask" / "FR4" 等电子硬件词汇，
    // 防止生图模型在画面背景中自行脑补电路走线花纹，全程使用纯粹的平面插画/丝网海报视觉术语。
    if (paletteMode == AiPaletteMode::LetAiChoose) {
        const QString bareClause = includeBareSubstrate
            ? QStringLiteral(
                "- Optional 5th Spot Color — %1 (~%2): "
                "You may use this 5th flat color for secondary mid-tone garments, shadows, or organic accents.\n\n").arg(bareName, hexBare)
            : QStringLiteral("\n");
        const QString colorCountStr = includeBareSubstrate ? QStringLiteral("5") : QStringLiteral("4");
        const QString flatColorList = includeBareSubstrate
            ? QStringLiteral("deep dark base, vivid mid-tone, chosen accent color, highlight color, and %1 (%2)").arg(bareName, hexBare)
            : QStringLiteral("deep dark base, vivid mid-tone, chosen accent color, and highlight color");

        const QString catalog = QStringLiteral(
            "Allowed Spot-Color Poster Palettes (Pick EXACTLY ONE Base Theme + ONE Accent Color that best matches the uploaded artwork):\n"
            "- Base Theme options (choose 1; each has a deep dark tone + vivid mid-tone + pure white #FFFFFF highlight — EXCEPT White theme uses pure jet black #111111 for line art and shadows):\n"
            "  * Red theme (deep dark maroon + bright vivid scarlet red + pure opaque white #FFFFFF)\n"
            "  * Blue theme (deep dark navy blue + vivid cobalt blue + pure opaque white #FFFFFF)\n"
            "  * Black theme (deep pitch black + matte charcoal gray + pure opaque white #FFFFFF)\n"
            "  * Green theme (deep dark forest green + vivid emerald green + pure opaque white #FFFFFF)\n"
            "  * Purple theme (deep dark plum + vivid royal violet + pure opaque white #FFFFFF)\n"
            "  * Yellow theme (deep dark ochre + vivid amber yellow + pure opaque white #FFFFFF)\n"
            "  * White theme (cool light-gray + pure white + pure opaque jet black #111111)\n"
            "- Accent Spot Color options (choose 1):\n"
            "  * Flat solid warm gold (~#E6B84C)\n"
            "  * Flat solid cool silver-gray (~#C8D0D8)\n"
            "  * Flat solid warm rose-gold (~#F0AA93)\n"
            "%1"
            "Before or alongside the image, briefly state which Base Theme + Accent Color you chose.\n\n").arg(bareClause);

        if (style == AiPromptStyle::FlatFourColor) {
            return QStringLiteral(
                "A full-bleed, edge-to-edge flat 2D graphic art illustration in a bold %1-color screenprint and vector poster aesthetic, "
                "transforming the uploaded source image into a crisp high-contrast flat poster style. "
                "Completely borderless and edge-to-edge, filling the entire canvas with zero frames, zero outlines around the canvas, zero margins, and zero ornamental borders.\n\n"
                "%2"
                "Strict Rendering Rules:\n"
                "- Use STRICTLY ONLY the %1 flat solid spot colors from your chosen palette (%3).\n"
                "- Pure flat unblended color blocks with razor-sharp hard edges, like clean vector art or flat spot-color screenprinting.\n"
                "- Strictly zero gradients, zero soft shading, zero glossy reflections, zero 3D lighting, and zero photographic textures.\n"
                "- Purely organic natural elements and clean anime cel-style graphic shapes only.\n"
                "- Faithfully keep the exact subject, pose, composition, and background elements from the uploaded image without inventing any extra geometric or mechanical patterns."
            ).arg(colorCountStr, catalog, flatColorList);
        }

        const QString bareZoneC = includeBareSubstrate
            ? QStringLiteral(
                "Zone C — Optional %1 (%2):\n"
                "- You may additionally use %1 (%2) with clean hard edges for secondary accents (kept strictly separate from Zone B).\n\n").arg(bareName, hexBare)
            : QString();

        return QStringLiteral(
            "A full-bleed, edge-to-edge 2D graphic art illustration transforming the uploaded source image into a monochrome-tonal shaded illustration with isolated flat accent highlights. "
            "Completely borderless and edge-to-edge, filling the entire canvas with zero frames, zero margins, and zero ornamental borders.\n\n"
            "%1"
            "Dual-Zone Color Architecture (CRITICAL — Follow Strictly using your chosen palette):\n"
            "Zone A — Soft Continuous Monochromatic Tonal Gradient Region:\n"
            "- Use ONLY a rich, smooth, soft-blended monochromatic tonal ramp transitioning continuously between your chosen deep dark base, vivid mid-tone, and highlight color.\n"
            "- IMPORTANT: Do NOT flatten Zone A into hard cel blocks — preserve rich, smooth airbrushed/painterly light-to-dark shading gradients across skin, hair, clothing, and background.\n"
            "- Keep crisp, clean dark contour line art around the character and major shapes.\n\n"
            "Zone B — Strictly Isolated Flat Accent Color Region (Your chosen warm gold / cool silver-gray / rose-gold):\n"
            "- Reserve the chosen accent color EXCLUSIVELY for key focal accents (e.g., hair ornaments, trims, blades, accessories, or featured details).\n"
            "- CRITICAL ISOLATION RULE: Every area in Zone B MUST be rendered as 100% pure flat solid spot color with razor-sharp hard edges — "
            "STRICTLY ZERO gradients, ZERO soft blending, ZERO glow/halo, and ZERO mixing with Zone A colors.\n\n"
            "%2"
            "Subject & Fidelity:\n"
            "- Purely organic natural elements and clean anime illustration shapes only.\n"
            "- Faithfully preserve the exact subject, pose, composition, and original scenery of the uploaded image without adding any extra mechanical, sci-fi, or geometric background lines."
        ).arg(catalog, bareZoneC);
    }

    const QString hexDark = colorHex(p.darkMask);
    const QString hexLight = colorHex(p.lightMask);
    const QString hexMetal = colorHex(p.metalColor);
    const QString hexSilk = colorHex(p.silkColor);

    const QString darkName = darkMaskEnglishName(p.maskColorName);
    const QString lightName = maskEnglishName(p.maskColorName);
    const QString metalName = finishEnglishName(p.finishTypeName);
    const QString silkName = silkEnglishName(p.isWhiteMask);

    if (style == AiPromptStyle::FlatFourColor) {
        const QString colorCountStr = includeBareSubstrate ? QStringLiteral("5") : QStringLiteral("4");
        const QString bareLine = includeBareSubstrate
            ? QStringLiteral("\n5. %1 (%2): For secondary mid-tone garments, organic highlights, and balanced tonal contrast.").arg(bareName, hexBare)
            : QString();

        return QStringLiteral(
            "A full-bleed, edge-to-edge flat 2D graphic art illustration in a bold %9-color screenprint and vector poster aesthetic, "
            "transforming the uploaded source image into a crisp high-contrast flat graphic style. "
            "Completely borderless and edge-to-edge, filling the entire canvas with zero frames, zero margins, and zero ornamental borders.\n\n"
            "Color Palette (Strictly %9 Flat Solid Spot Colors Only):\n"
            "1. %1 (%2): For the dark background base, deep shadows, recessed silhouettes, and crisp dark line art.\n"
            "2. %3 (%4): For mid-tone illuminated surfaces, primary garments/objects, and vivid graphic accents.\n"
            "3. %5 (%6): For featured warm/cool accent areas such as hair, ornaments, trims, key focal details, and delicate decorative accents.\n"
            "4. %7 (%8): For skin, brightest highlights, bright sky gaps, and crisp high-contrast focal lighting.%10\n\n"
            "Strict Rendering Rules:\n"
            "- Pure flat unblended color blocks with razor-sharp hard edges, like clean vector art or flat spot-color screenprinting.\n"
            "- Strictly zero gradients, zero soft shading, zero glossy reflections, zero 3D lighting, and zero photographic textures.\n"
            "- Purely organic natural elements and clean anime cel-style graphic shapes only.\n"
            "- Faithfully keep the exact subject, pose, composition, and original background elements from the uploaded image without inventing any extra geometric or mechanical patterns."
        ).arg(darkName, hexDark, lightName, hexLight, metalName, hexMetal, silkName, hexSilk, colorCountStr, bareLine);
    }

    // 实验版：轮廓清晰 + 阻焊-丝印之间保留平滑单色渐变（兼容网点灰度调节）+ 金属区独立纯平专色标注（全程无 PCB/电路词）
    const QString bareZoneC = includeBareSubstrate
        ? QStringLiteral(
            "Zone C — Optional %1 (%2):\n"
            "- You may additionally use %1 (%2) with clean hard edges for secondary organic accents (kept strictly separate from Zone B).\n\n").arg(bareName, hexBare)
        : QString();

    return QStringLiteral(
        "A full-bleed, edge-to-edge 2D graphic art illustration transforming the uploaded source image into a monochrome-tonal shaded illustration with isolated flat accent highlights. "
        "Completely borderless and edge-to-edge, filling the entire canvas with zero frames, zero margins, and zero ornamental borders.\n\n"
        "Dual-Zone Color Architecture (CRITICAL — Follow Strictly):\n"
        "Zone A — Soft Continuous Monochromatic Tonal Gradient Region:\n"
        "- Use ONLY a rich, smooth, soft-blended monochromatic tonal ramp transitioning continuously between:\n"
        "  * Deep shadow tone: %1 (%2)\n"
        "  * Mid-tone base: %3 (%4)\n"
        "  * Bright highlight tone: %5 (%6)\n"
        "- IMPORTANT: Do NOT flatten Zone A into hard cel blocks — preserve rich, smooth airbrushed/painterly light-to-dark shading gradients across skin, hair, clothing, and background.\n"
        "- Keep crisp, clean dark contour line art around the character and major shapes.\n\n"
        "Zone B — Strictly Isolated Flat Accent Color Region (%7: %8):\n"
        "- Reserve %7 (%8) EXCLUSIVELY for designated focal accent elements (e.g., hair ornaments, trims, blades, accessories, or key focal details).\n"
        "- CRITICAL ISOLATION RULE: Every area in Zone B MUST be rendered as 100% pure flat solid %8 with razor-sharp hard edges — "
        "STRICTLY ZERO gradients, ZERO soft anti-aliased blending, ZERO glow/halo, and ZERO mixing between %8 and Zone A colors.\n"
        "- Treat Zone B as an independent flat spot-color layer cleanly separated from the shaded Zone A regions.\n\n"
        "%9"
        "Subject & Fidelity:\n"
        "- Purely organic natural elements and clean anime illustration shapes only.\n"
        "- Faithfully preserve the exact subject, pose, composition, and original scenery of the uploaded image without adding any extra mechanical, sci-fi, or geometric background lines."
    ).arg(darkName, hexDark, lightName, hexLight, silkName, hexSilk, metalName, hexMetal, bareZoneC);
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
    AiPreprocessConfigDialog(const AiPreprocessBoardPalette& projectPalette,
                             const QImage& initImage,
                             AiPlatform initPlatform,
                             AiPromptStyle initStyle,
                             AiPaletteMode initPaletteMode,
                             bool initIncludeBare,
                             QWidget* parent = nullptr)
        : QDialog(parent),
          m_projectPalette(projectPalette),
          m_palette(AiPreprocessDialog::detectPaletteFromImage(initImage, projectPalette)),
          m_sourceImage(initImage) {
        setWindowTitle(AppLang::tr("AI 自动预处理 — 提示词配置与注意事项",
                                   "AI Auto-Preprocess — Prompt & Risk Notice"));
        resize(800, 760);
        setMinimumSize(660, 600);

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

        // 2. PCB 配色策略（两个选项：自动检测/手动修改 vs 交由 AI 挑选）
        QGroupBox* palGroup = new QGroupBox(AppLang::tr("PCB 配色方案", "PCB Color Palette"), this);
        QVBoxLayout* palOuter = new QVBoxLayout(palGroup);
        palOuter->setSpacing(6);

        QHBoxLayout* palModeRow = new QHBoxLayout;
        m_radioPalSpecified = new QRadioButton(AppLang::tr("指定配色（已按原图自动检测，可手动修改）",
                                                           "Specify Palette (Auto-detected from image, editable)"), palGroup);
        m_radioPalAiPick = new QRadioButton(AppLang::tr("让 AI 自动挑选最合适的 PCB 配色",
                                                        "Let AI Pick Best PCB Palette"), palGroup);
        palModeRow->addWidget(m_radioPalSpecified);
        palModeRow->addWidget(m_radioPalAiPick);
        palModeRow->addStretch();
        if (initPaletteMode == AiPaletteMode::LetAiChoose) m_radioPalAiPick->setChecked(true);
        else m_radioPalSpecified->setChecked(true);
        palOuter->addLayout(palModeRow);

        m_palManualBox = new QWidget(palGroup);
        QVBoxLayout* manualLay = new QVBoxLayout(m_palManualBox);
        manualLay->setContentsMargins(0, 2, 0, 0);
        manualLay->setSpacing(6);

        QHBoxLayout* comboRow = new QHBoxLayout;
        comboRow->setSpacing(8);
        comboRow->addWidget(new QLabel(AppLang::tr("阻焊色:", "Solder Mask:"), m_palManualBox));
        m_comboMask = new QComboBox(m_palManualBox);
        const QStringList maskKeys = {
            QStringLiteral("红色"), QStringLiteral("蓝色"), QStringLiteral("黑色"),
            QStringLiteral("绿色"), QStringLiteral("白色"), QStringLiteral("黄色"), QStringLiteral("紫色")
        };
        const QStringList maskLabels = {
            AppLang::tr("红色", "Red"), AppLang::tr("蓝色", "Blue"), AppLang::tr("黑色", "Black"),
            AppLang::tr("绿色", "Green"), AppLang::tr("白色", "White"), AppLang::tr("黄色", "Yellow"),
            AppLang::tr("紫色", "Purple")
        };
        for (int i = 0; i < maskKeys.size(); ++i) m_comboMask->addItem(maskLabels[i], maskKeys[i]);

        comboRow->addWidget(m_comboMask);
        comboRow->addWidget(new QLabel(AppLang::tr("表面工艺:", "Finish:"), m_palManualBox));
        m_comboFinish = new QComboBox(m_palManualBox);
        const QStringList finishKeys = {
            QStringLiteral("沉金 (金黄色)"), QStringLiteral("喷锡 (银色)"), QStringLiteral("OSP (玫瑰金)")
        };
        const QStringList finishLabels = {
            AppLang::tr("沉金 (金黄色)", "ENIG Gold"),
            AppLang::tr("喷锡 (银色)", "HASL Silver"),
            AppLang::tr("OSP (玫瑰金)", "OSP Rose Gold")
        };
        for (int i = 0; i < finishKeys.size(); ++i) m_comboFinish->addItem(finishLabels[i], finishKeys[i]);
        comboRow->addWidget(m_comboFinish);

        QPushButton* btnAutoDetect = new QPushButton(AppLang::tr("重新自动检测", "Auto-Detect"), m_palManualBox);
        comboRow->addWidget(btnAutoDetect);
        comboRow->addStretch();
        manualLay->addLayout(comboRow);

        QHBoxLayout* swatchRow = new QHBoxLayout;
        swatchRow->setSpacing(10);
        auto makeSwatch = [&](QLabel*& boxOut, QLabel*& txtOut) {
            QWidget* chip = new QWidget(m_palManualBox);
            QHBoxLayout* cl = new QHBoxLayout(chip);
            cl->setContentsMargins(2, 2, 2, 2);
            cl->setSpacing(5);
            boxOut = new QLabel(chip);
            boxOut->setFixedSize(16, 16);
            txtOut = new QLabel(chip);
            txtOut->setStyleSheet(QStringLiteral("font-size: 11.5px;"));
            cl->addWidget(boxOut);
            cl->addWidget(txtOut);
            swatchRow->addWidget(chip);
        };
        makeSwatch(m_swDarkBox, m_swDarkTxt);
        makeSwatch(m_swLightBox, m_swLightTxt);
        makeSwatch(m_swMetalBox, m_swMetalTxt);
        makeSwatch(m_swSilkBox, m_swSilkTxt);
        makeSwatch(m_swBareBox, m_swBareTxt);
        swatchRow->addStretch();
        manualLay->addLayout(swatchRow);
        palOuter->addWidget(m_palManualBox);

        m_chkBareSubstrate = new QCheckBox(
            AppLang::tr("增加「裸露基材开窗」作为第 5 色（写入提示词）",
                        "Include 'Bare FR4 Substrate Window' as 5th color in prompt"), palGroup);
        m_chkBareSubstrate->setChecked(initIncludeBare);
        palOuter->addWidget(m_chkBareSubstrate);
        root->addWidget(palGroup);

        auto syncPaletteCombosAndSwatches = [this]() {
            if (m_comboMask) {
                QSignalBlocker b(m_comboMask);
                const int idx = m_comboMask->findData(m_palette.maskColorName);
                if (idx >= 0) m_comboMask->setCurrentIndex(idx);
            }
            if (m_comboFinish) {
                QSignalBlocker b(m_comboFinish);
                const int idx = m_comboFinish->findData(m_palette.finishTypeName);
                if (idx >= 0) m_comboFinish->setCurrentIndex(idx);
            }
            auto setSw = [](QLabel* box, QLabel* txt, const QString& label, const QColor& col) {
                if (!box || !txt) return;
                const QString hx = colorHex(col);
                box->setStyleSheet(QStringLiteral("background: %1; border: 1px solid #64748b; border-radius: 3px;").arg(hx));
                txt->setText(QStringLiteral("%1 (%2)").arg(label, hx));
            };
            setSw(m_swDarkBox, m_swDarkTxt, AppLang::tr("深阻焊", "Dark Mask"), m_palette.darkMask);
            setSw(m_swLightBox, m_swLightTxt, AppLang::tr("浅阻焊", "Light Mask"), m_palette.lightMask);
            setSw(m_swMetalBox, m_swMetalTxt, finishShortTag(m_palette.finishTypeName), m_palette.metalColor);
            setSw(m_swSilkBox, m_swSilkTxt, AppLang::tr("丝印", "Silkscreen"), m_palette.silkColor);
            const QColor bareCol = m_palette.bareSubstrateColor.isValid() ? m_palette.bareSubstrateColor : ImageProcessor::getBareSubstrateColor();
            setSw(m_swBareBox, m_swBareTxt, AppLang::tr("基材开窗", "Bare FR4"), bareCol);
            const bool showBare = m_chkBareSubstrate && m_chkBareSubstrate->isChecked();
            if (m_swBareBox && m_swBareBox->parentWidget()) m_swBareBox->parentWidget()->setVisible(showBare);
        };
        syncPaletteCombosAndSwatches();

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
        connect(btnPickImg, &QPushButton::clicked, this, [this, refreshImgPreview, syncPaletteCombosAndSwatches]() {
            const QString path = QFileDialog::getOpenFileName(
                this, AppLang::tr("选择要交给 AI 预处理的图片", "Select Image for AI Preprocessing"),
                QString(), QStringLiteral("Images (*.png *.jpg *.jpeg *.webp *.bmp);;All Files (*.*)"));
            if (path.isEmpty()) return;
            QImage loaded(path);
            if (!loaded.isNull()) {
                m_sourceImage = loaded;
                m_palette = AiPreprocessDialog::detectPaletteFromImage(m_sourceImage, m_projectPalette);
                syncPaletteCombosAndSwatches();
                refreshImgPreview();
                if (m_promptEdit) {
                    m_promptEdit->setPlainText(AiPreprocessDialog::buildPrompt(
                        m_palette, selectedStyle(), selectedPaletteMode(), includeBareSubstrate()));
                }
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

        auto refreshPrompt = [this, syncPaletteCombosAndSwatches]() {
            if (m_palManualBox) {
                m_palManualBox->setEnabled(selectedPaletteMode() == AiPaletteMode::Specified);
            }
            syncPaletteCombosAndSwatches();
            m_promptEdit->setPlainText(AiPreprocessDialog::buildPrompt(
                m_palette, selectedStyle(), selectedPaletteMode(), includeBareSubstrate()));
        };
        connect(m_radioFlat, &QRadioButton::toggled, this, [refreshPrompt](bool on) { if (on) refreshPrompt(); });
        connect(m_radioHalftone, &QRadioButton::toggled, this, [refreshPrompt](bool on) { if (on) refreshPrompt(); });
        connect(m_radioPalSpecified, &QRadioButton::toggled, this, [refreshPrompt](bool on) { if (on) refreshPrompt(); });
        connect(m_radioPalAiPick, &QRadioButton::toggled, this, [refreshPrompt](bool on) { if (on) refreshPrompt(); });
        connect(m_chkBareSubstrate, &QCheckBox::toggled, this, [refreshPrompt](bool) { refreshPrompt(); });
        auto onManualPaletteChanged = [this, syncPaletteCombosAndSwatches, refreshPrompt](int) {
            if (!m_comboMask || !m_comboFinish) return;
            m_palette = AiPreprocessDialog::paletteFromKeys(
                m_comboMask->currentData().toString(),
                m_comboFinish->currentData().toString());
            syncPaletteCombosAndSwatches();
            refreshPrompt();
        };
        connect(m_comboMask, QOverload<int>::of(&QComboBox::currentIndexChanged), this, onManualPaletteChanged);
        connect(m_comboFinish, QOverload<int>::of(&QComboBox::currentIndexChanged), this, onManualPaletteChanged);
        connect(btnAutoDetect, &QPushButton::clicked, this, [this, syncPaletteCombosAndSwatches, refreshPrompt]() {
            m_palette = AiPreprocessDialog::detectPaletteFromImage(m_sourceImage, m_projectPalette);
            syncPaletteCombosAndSwatches();
            refreshPrompt();
        });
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

    AiPaletteMode selectedPaletteMode() const {
        return (m_radioPalAiPick && m_radioPalAiPick->isChecked())
            ? AiPaletteMode::LetAiChoose
            : AiPaletteMode::Specified;
    }

    AiPreprocessBoardPalette selectedPalette() const { return m_palette; }

    bool includeBareSubstrate() const { return m_chkBareSubstrate && m_chkBareSubstrate->isChecked(); }

    QString promptText() const {
        return m_promptEdit ? m_promptEdit->toPlainText().trimmed() : QString();
    }

    QImage sourceImage() const { return m_sourceImage; }

private:
    AiPreprocessBoardPalette m_projectPalette;
    AiPreprocessBoardPalette m_palette;
    QImage m_sourceImage;
    QWidget* m_palManualBox = nullptr;
    QRadioButton* m_radioPalSpecified = nullptr;
    QRadioButton* m_radioPalAiPick = nullptr;
    QComboBox* m_comboMask = nullptr;
    QComboBox* m_comboFinish = nullptr;
    QLabel* m_swDarkBox = nullptr;
    QLabel* m_swDarkTxt = nullptr;
    QLabel* m_swLightBox = nullptr;
    QLabel* m_swLightTxt = nullptr;
    QLabel* m_swMetalBox = nullptr;
    QLabel* m_swMetalTxt = nullptr;
    QLabel* m_swSilkBox = nullptr;
    QLabel* m_swSilkTxt = nullptr;
    QLabel* m_swBareBox = nullptr;
    QLabel* m_swBareTxt = nullptr;
    QCheckBox* m_chkBareSubstrate = nullptr;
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
    : QDialog(parent, Qt::Window | Qt::WindowMinimizeButtonHint | Qt::WindowCloseButtonHint) {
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
    bottomRow->setSpacing(8);
    m_statusLabel = new QLabel(this);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #9aa4b2; font-size: 12px;"));

    m_btnPasteImage = new QPushButton(this);
    m_btnPasteImage->setProperty("accent", true);
    connect(m_btnPasteImage, &QPushButton::clicked, this, &AiPreprocessDialog::pasteImageFromClipboard);

    m_btnImportFile = new QPushButton(this);
    connect(m_btnImportFile, &QPushButton::clicked, this, &AiPreprocessDialog::pickAndImportDownloadedImage);

    bottomRow->addWidget(m_statusLabel, 1);
    bottomRow->addWidget(m_btnPasteImage);
    bottomRow->addWidget(m_btnImportFile);
    root->addLayout(bottomRow);

    // 窗口内直接按 Ctrl+V 即可把浏览器里复制的 AI 生成图一键粘贴导入
    auto* pasteShortcut = new QShortcut(QKeySequence::Paste, this);
    pasteShortcut->setContext(Qt::WindowShortcut);
    connect(pasteShortcut, &QShortcut::activated, this, &AiPreprocessDialog::pasteImageFromClipboard);

    retranslateUi();
}

bool AiPreprocessDialog::openWithBoardPalette(const AiPreprocessBoardPalette& palette,
                                              const QImage& sourceImage,
                                              QWidget* modalParent) {
    m_palette = palette;
    const QImage initImg = !sourceImage.isNull() ? sourceImage : m_sourceImage;
    AiPreprocessConfigDialog cfg(palette, initImg, m_platform, m_style, m_paletteMode, m_includeBareSubstrate,
                                 modalParent ? modalParent : parentWidget());
    if (cfg.exec() != QDialog::Accepted) return false;

    m_platform = cfg.selectedPlatform();
    m_style = cfg.selectedStyle();
    m_paletteMode = cfg.selectedPaletteMode();
    m_includeBareSubstrate = cfg.includeBareSubstrate();
    m_palette = cfg.selectedPalette();
    m_currentPrompt = cfg.promptText();
    m_sourceImage = cfg.sourceImage();

    // 若用户采用指定配色（自动检测或手动微调），立即同步到主工作台全局阻焊色与表面工艺
    if (m_paletteMode == AiPaletteMode::Specified) {
        emit paletteConfirmed(m_palette.maskColorName, m_palette.finishTypeName);
    }

    if (m_comboPlatform) {
        QSignalBlocker b(m_comboPlatform);
        m_comboPlatform->setCurrentIndex(int(m_platform));
    }
    if (m_promptView) {
        m_promptView->setPlainText(m_currentPrompt);
    }

    // 直接使用系统默认浏览器打开，同时复制提示词并展示精简助手小窗
    openCurrentPlatformInSystemBrowser();
    if (modalParent) {
        // 当从模态窗口（如「导入图纸与板框尺寸裁剪」）内触发时，以模态层级置顶运行，避免被导入窗口遮挡或拦截点击
        setWindowModality(Qt::ApplicationModal);
        exec();
    } else {
        setWindowModality(Qt::NonModal);
        show();
        raise();
        activateWindow();
    }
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

void AiPreprocessDialog::pasteImageFromClipboard() {
    const QClipboard* cb = QApplication::clipboard();
    const QMimeData* mime = cb ? cb->mimeData() : nullptr;

    QString importPath;
    if (mime && mime->hasUrls()) {
        for (const QUrl& u : mime->urls()) {
            if (!u.isLocalFile()) continue;
            const QString localPath = u.toLocalFile();
            if (QFileInfo::exists(localPath) && !QImageReader::imageFormat(localPath).isEmpty()) {
                importPath = localPath;
                break;
            }
        }
    }

    if (importPath.isEmpty()) {
        QImage pasted;
        if (mime && mime->hasImage()) {
            pasted = qvariant_cast<QImage>(mime->imageData());
        }
        if (pasted.isNull() && cb) {
            pasted = cb->image();
        }
        if (pasted.isNull()) {
            if (m_statusLabel) {
                m_statusLabel->setText(AppLang::tr(
                    "剪贴板中当前不是图片：请先在浏览器右键「复制图片」，再回到本窗口按 Ctrl+V 或点「③ 粘贴图片导入」。",
                    "No image in clipboard: right-click 'Copy Image' in your browser first, then press Ctrl+V here."));
            }
            return;
        }
        const QString tempDir = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                    .filePath(QStringLiteral("pcblg_ai_paste"));
        QDir().mkpath(tempDir);
        const QString savePath = QDir(tempDir).filePath(
            QStringLiteral("ai_paste_%1.png").arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(8)));
        if (!pasted.save(savePath, "PNG")) {
            if (m_statusLabel) {
                m_statusLabel->setText(AppLang::tr("保存粘贴的图片失败，请改用「选择下载的图片...」。",
                                                   "Failed to save pasted image. Try 'Select Downloaded Image...'."));
            }
            return;
        }
        importPath = savePath;
    }

    emit importDownloadedImageRequested(importPath);
    if (windowModality() != Qt::NonModal) {
        accept();
    } else {
        hide();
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
    emit importDownloadedImageRequested(path);
    if (windowModality() != Qt::NonModal) {
        accept();
    } else {
        hide();
    }
}

void AiPreprocessDialog::retranslateUi() {
    setWindowTitle(AppLang::tr("AI 自动预处理助手 — PCB_lightgraph", "AI Auto-Preprocess Assistant — PCB_lightgraph"));
    if (m_btnOpenBrowser) m_btnOpenBrowser->setText(AppLang::tr("在系统浏览器打开", "Open in Browser"));
    if (m_btnCopyPrompt) m_btnCopyPrompt->setText(AppLang::tr("① 复制提示词", "1. Copy Prompt"));
    if (m_btnCopyImage) m_btnCopyImage->setText(AppLang::tr("② 复制原图", "2. Copy Image"));
    if (m_btnPasteImage) m_btnPasteImage->setText(AppLang::tr("③ 粘贴图片导入 (Ctrl+V)", "3. Paste Image (Ctrl+V)"));
    if (m_btnImportFile) m_btnImportFile->setText(AppLang::tr("选择下载的图片...", "Select File..."));
    if (m_guideLabel) {
        m_guideLabel->setText(AppLang::tr(
            "已通过系统默认浏览器打开 AI 页面：\n"
            "① 提示词已自动复制到剪贴板，切到浏览器按 Ctrl+V 粘贴提示词；\n"
            "② 点「② 复制原图」再切到浏览器按 Ctrl+V 粘贴原图（或手动上传）；\n"
            "③ AI 生成完成后，右键「复制图片」回到本窗口直接按 Ctrl+V（或点「③ 粘贴图片导入」/「选择下载的图片...」）即可导回 PCB_lightgraph。",
            "AI page opened in your system browser:\n"
            "1. Prompt is copied — switch to browser and press Ctrl+V;\n"
            "2. Click '2. Copy Image' and press Ctrl+V in browser (or upload manually);\n"
            "3. Right-click 'Copy Image' on the AI result, then press Ctrl+V here (or click '3. Paste Image' / 'Select File...')."));
    }
}

void AiPreprocessDialog::closeEvent(QCloseEvent* event) {
    if (windowModality() != Qt::NonModal) {
        reject();
        event->accept();
        return;
    }
    hide();
    event->ignore();
}

#include "aipreprocessdialog.moc"
