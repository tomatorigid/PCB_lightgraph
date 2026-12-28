#ifndef AIPREPROCESSDIALOG_H
#define AIPREPROCESSDIALOG_H

#include <QColor>
#include <QDialog>
#include <QImage>
#include <QString>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;

struct AiPreprocessBoardPalette {
    QString maskColorName;   // 阻焊颜色名（如 "红色" / "蓝色"）
    QString finishTypeName;  // 表面工艺名（如 "沉金 (金黄色)" / "喷锡 (银色)" / "OSP (玫瑰金)"）
    bool isWhiteMask = false;
    QColor darkMask;         // 深阻焊（无敷铜）
    QColor lightMask;        // 浅阻焊（敷铜）
    QColor metalColor;       // 沉金 / 喷锡 / OSP 金属色
    QColor silkColor;        // 丝印色（白或黑）
};

enum class AiPlatform {
    Doubao = 0,
    Gemini = 1,
    ChatGPT = 2
};

enum class AiPromptStyle {
    FlatFourColor = 0,       // 经典 4 色纯平海报版
    HalftoneGradient = 1     // 实验版：轮廓清晰 + 阻焊-丝印渐变（兼容网点）+ 金属独立纯平专色标注
};

class AiPreprocessDialog : public QDialog {
    Q_OBJECT
public:
    explicit AiPreprocessDialog(QWidget* parent = nullptr);
    ~AiPreprocessDialog() override = default;

    // 每次触发时调用：先弹出风险提示与参数配置弹窗，确认后直接用系统默认浏览器打开对应 AI 页面，并显示精简复制/导回助手小窗
    bool openWithBoardPalette(const AiPreprocessBoardPalette& palette,
                              const QImage& sourceImage = QImage(),
                              QWidget* modalParent = nullptr);

    void retranslateUi();

    static QString buildPrompt(const AiPreprocessBoardPalette& palette, AiPromptStyle style);
    static QString platformUrl(AiPlatform platform, const QString& promptForUrl = QString());
    static QString platformDisplayName(AiPlatform platform);

signals:
    void importDownloadedImageRequested(const QString& filePath);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void openCurrentPlatformInSystemBrowser();
    void copyPromptToClipboard();
    void copySourceImageToClipboard();
    void pickAndImportDownloadedImage();

    AiPreprocessBoardPalette m_palette;
    QImage m_sourceImage;
    AiPlatform m_platform = AiPlatform::Doubao;
    AiPromptStyle m_style = AiPromptStyle::FlatFourColor;
    QString m_currentPrompt;

    QComboBox* m_comboPlatform = nullptr;
    QLabel* m_guideLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPlainTextEdit* m_promptView = nullptr;
    QPushButton* m_btnCopyPrompt = nullptr;
    QPushButton* m_btnCopyImage = nullptr;
    QPushButton* m_btnOpenBrowser = nullptr;
    QPushButton* m_btnImportFile = nullptr;
};

#endif // AIPREPROCESSDIALOG_H
