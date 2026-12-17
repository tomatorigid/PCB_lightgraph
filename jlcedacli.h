#ifndef JLCEDACLI_H
#define JLCEDACLI_H

#include <QObject>
#include <QString>
#include <functional>

/**
 * @brief 嘉立创 EDA 专业版命令行客户端（lceda-pro / easyeda-pro）异步集成助手
 *
 * 用于：
 * 1. 自动检测客户端 CLI 与当前运行模式（HALF_OFFLINE / OFFLINE / ONLINE）；
 * 2. 一键导入 .eprj3 工程并自动进入 3D 预览（不关闭本软件）；
 * 3. 利用嘉立创一键 PCB 打样接口（getPcbOrderUrl）静默生成制版资料并直达在线 PCB 下单网页。
 */
class JlcEdaCli {
public:
    struct ModeInfo {
        bool cliFound = false;
        bool bridgeConnected = false;
        QString exePath;
        QString mode;   // "HALF_OFFLINE" / "OFFLINE" / "ONLINE" / ""
        QString error;

        bool isHalfOfflineOrOffline() const {
            return bridgeConnected && (mode == QStringLiteral("HALF_OFFLINE") || mode == QStringLiteral("OFFLINE"));
        }
        bool isHalfOffline() const {
            return bridgeConnected && mode == QStringLiteral("HALF_OFFLINE");
        }
        bool isOffline() const {
            return bridgeConnected && mode == QStringLiteral("OFFLINE");
        }
    };

    struct ActionResult {
        bool ok = false;
        QString sessionId;
        QString orderUrl;
        QString error;
        bool switchedModeForOrder = false;
        bool silkSyncedIn3D = false;
        bool autoConfirmedColorSilk = false;
    };

    static QString findExecutable();
    static QString officialDownloadUrl();

    static void detectModeAsync(QObject* context,
                                std::function<void(const ModeInfo&)> onDone);

    // keepSessionOpen=true 时保留 CLI 会话 ID，便于用户紧接着点「一键 PCB 打样」复用同一窗口（避免同工程双开冲突），
    // 弹窗关闭时再调用 releaseSessionAsync(keepWindow=true) 优雅释放会话但保留可见窗口。
    // onProgress(percent, stageText)：percent 为 0..100 的实时进度百分比（优先读取嘉立创软件内部进度条）。
    static void openIn3DPreviewAsync(const QString& exePath,
                                     const QString& eprj3FilePath,
                                     const QString& existingSessionId,
                                     bool isColorSilk,
                                     const QString& maskColorKey,
                                     const QString& surfaceFinishKey,
                                     QObject* context,
                                     std::function<void(int, const QString&)> onProgress,
                                     std::function<void(const ActionResult&)> onDone);

    static void openInPcbEditorAsync(const QString& exePath,
                                     const QString& eprj3FilePath,
                                     const QString& existingSessionId,
                                     QObject* context,
                                     std::function<void(int, const QString&)> onProgress,
                                     std::function<void(const ActionResult&)> onDone);

    static void orderPcbOneClickAsync(const QString& exePath,
                                      const QString& eprj3FilePath,
                                      const QString& existingSessionId,
                                      bool isColorSilk,
                                      QObject* context,
                                      std::function<void(int, const QString&)> onProgress,
                                      std::function<void(const ActionResult&)> onDone);

    static void releaseSessionAsync(const QString& exePath,
                                    const QString& sessionId,
                                    bool destroyWindow = false);
};

#endif // JLCEDACLI_H
