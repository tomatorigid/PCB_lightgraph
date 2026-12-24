#ifndef JLCEDACLI_H
#define JLCEDACLI_H

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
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

    struct DriverEdaResult {
        bool ok = false;
        QString sessionId;
        QString projectUuid;
        QString projectName;
        QString boardName;
        int schPlacedCount = 0;
        int pcbMovedCount = 0;
        bool importedToPcb = false;
        bool outlineCreated = false;
        int standoffHolesCreated = 0;
        QJsonArray livePcbComponents; // 从嘉立创真实 PCB 回读的器件坐标 [{refDes, xMm, yMm, side, rotationDeg}]
        QStringList missingDevices;
        QString error;
    };

    /**
     * @brief 通过嘉立创 EDA 专业版 CLI 在真实工程中放置立创官方原理图符号、自动连线标网，
     *        同步导入 PCB 真实封装并按物理坐标摆好正面光源与背面驱动器件、板框及铜柱定位孔，
     *        并回读嘉立创 PCB 中实际的器件坐标供热仿真使用。
     */
    static void buildDriverCircuitInEdaAsync(const QString& exePath,
                                             const QJsonObject& designPayload,
                                             bool keepWindowOpen,
                                             QObject* context,
                                             std::function<void(int, const QString&)> onProgress,
                                             std::function<void(const DriverEdaResult&)> onDone);

    /**
     * @brief 从正在运行的嘉立创 EDA 专业版 PCB 窗口中实时回读所有已摆放器件的真实物理坐标与所在层，
     *        供本软件在真实 PCB 布局基础上运行 2D 空间热仿真与电路核算。
     */
    static void readLivePcbLayoutAsync(const QString& exePath,
                                       const QString& existingSessionId,
                                       const QString& projectNameHint,
                                       double boardHeightMm,
                                       QObject* context,
                                       std::function<void(const DriverEdaResult&)> onDone);

    static void releaseSessionAsync(const QString& exePath,
                                    const QString& sessionId,
                                    bool destroyWindow = false);
};

#endif // JLCEDACLI_H
