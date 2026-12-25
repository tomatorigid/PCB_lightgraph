#ifndef APPINFO_H
#define APPINFO_H

// ============================================================================
// PCB_lightgraph 全局版本与项目信息常量（唯一真相来源）
// 修改下方三个版本号常量即可自动同步：
//   - 主窗口标题栏 & 欢迎/关于窗口
//   - QCoreApplication::applicationVersion()
//   - MCP Server 握手信息 (serverInfo.version)
//   - Windows EXE 文件属性版本信息 (app.rc -> VS_VERSION_INFO)
// ============================================================================
#define PCBLG_APP_NAME          "PCB_lightgraph"
#define PCBLG_VERSION_MAJOR     1
#define PCBLG_VERSION_MINOR     9
#define PCBLG_VERSION_PATCH     0
#define PCBLG_VERSION_SUFFIX    "-dev"

#define PCBLG_STR_IMPL(x)       #x
#define PCBLG_STR(x)            PCBLG_STR_IMPL(x)
#define PCBLG_VERSION_STR       PCBLG_STR(PCBLG_VERSION_MAJOR) "." PCBLG_STR(PCBLG_VERSION_MINOR) "." PCBLG_STR(PCBLG_VERSION_PATCH) PCBLG_VERSION_SUFFIX
#define PCBLG_VERSION_TAG       "v" PCBLG_VERSION_STR

#define PCBLG_GITHUB_URL        "https://github.com/tomatorigid/PCB_lightgraph"
#define PCBLG_QQ_GROUP_NUMBER   "734946967"
#define PCBLG_QQ_GROUP_JOIN_URL "https://qm.qq.com/q/w8af77CnDi"

#ifdef __cplusplus
#include <QString>

namespace AppInfo {

inline constexpr int kVersionMajor = PCBLG_VERSION_MAJOR;
inline constexpr int kVersionMinor = PCBLG_VERSION_MINOR;
inline constexpr int kVersionPatch = PCBLG_VERSION_PATCH;

inline QString name() { return QStringLiteral(PCBLG_APP_NAME); }
inline QString versionString() { return QStringLiteral(PCBLG_VERSION_STR); }
inline QString versionTag() { return QStringLiteral(PCBLG_VERSION_TAG); }
inline QString windowTitle() { return name() + QLatin1Char(' ') + versionTag(); }
inline QString githubUrl() { return QStringLiteral(PCBLG_GITHUB_URL); }
inline QString qqGroupNumber() { return QStringLiteral(PCBLG_QQ_GROUP_NUMBER); }
inline QString qqGroupJoinUrl() { return QStringLiteral(PCBLG_QQ_GROUP_JOIN_URL); }

} // namespace AppInfo
#endif // __cplusplus

#endif // APPINFO_H
