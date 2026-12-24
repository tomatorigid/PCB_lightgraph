#include "jlcedacli.h"
#include "applang.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QFile>
#include <QTemporaryDir>
#include <QMetaObject>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>
#include <atomic>
#include <cmath>
#include <memory>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

struct CliJsonReply {
    bool ok = false;
    QJsonObject json;
    QString error;
    int exitCode = -1;
};

QJsonObject extractJsonObject(const QByteArray& raw)
{
    const QByteArray trimmed = raw.trimmed();
    if (trimmed.isEmpty()) return {};

    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(trimmed, &err);
    if (err.error == QJsonParseError::NoError && doc.isObject()) {
        return doc.object();
    }

    // 兜底：若输出包含多行日志，尝试从最后一个 '{' 开始解析
    const int firstBrace = trimmed.indexOf('{');
    const int lastBrace = trimmed.lastIndexOf('}');
    if (firstBrace >= 0 && lastBrace > firstBrace) {
        doc = QJsonDocument::fromJson(trimmed.mid(firstBrace, lastBrace - firstBrace + 1), &err);
        if (err.error == QJsonParseError::NoError && doc.isObject()) {
            return doc.object();
        }
    }
    return {};
}

CliJsonReply runCliJsonSync(const QString& exePath, const QStringList& args, int timeoutMs)
{
    CliJsonReply reply;
    QProcess proc;
    proc.setProgram(exePath);
    proc.setArguments(args);
    proc.start();
    if (!proc.waitForStarted(5000)) {
        reply.error = AppLang::tr("无法启动嘉立创 EDA CLI：%1", "Failed to start JLCEDA CLI: %1").arg(proc.errorString());
        return reply;
    }
    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished(1500);
        reply.error = AppLang::tr("嘉立创 EDA CLI 执行超时（%1 秒）", "JLCEDA CLI timed out (%1 s)").arg(timeoutMs / 1000);
        return reply;
    }

    reply.exitCode = proc.exitCode();
    const QByteArray stdoutData = proc.readAllStandardOutput();
    const QByteArray stderrData = proc.readAllStandardError();

    QJsonObject obj = extractJsonObject(stdoutData);
    if (obj.isEmpty()) {
        obj = extractJsonObject(stderrData);
    }
    reply.json = obj;

    if (!obj.isEmpty()) {
        reply.ok = obj.value(QStringLiteral("ok")).toBool(false);
        if (!reply.ok) {
            const QJsonValue errVal = obj.value(QStringLiteral("error"));
            if (errVal.isObject()) {
                reply.error = errVal.toObject().value(QStringLiteral("message")).toString();
            } else {
                reply.error = errVal.toString();
            }
            if (reply.error.isEmpty()) {
                reply.error = QString::fromUtf8(stdoutData.isEmpty() ? stderrData : stdoutData).trimmed();
            }
        }
    } else {
        reply.ok = false;
        const QString rawText = QString::fromUtf8(stderrData.isEmpty() ? stdoutData : stderrData).trimmed();
        reply.error = rawText.isEmpty()
            ? AppLang::tr("嘉立创 EDA CLI 未返回有效响应（请确认嘉立创 EDA 客户端正在运行）",
                          "JLCEDA CLI returned no JSON response (make sure JLCEDA Pro client is running)")
            : rawText.left(300);
    }
    return reply;
}

QString extractSessionId(const QJsonObject& openJson)
{
    const QJsonValue val = openJson.value(QStringLiteral("value"));
    if (val.isObject()) {
        const QJsonValue sid = val.toObject().value(QStringLiteral("sessionId"));
        if (sid.isString()) return sid.toString();
        if (sid.isDouble()) return QString::number(qint64(sid.toDouble()));
    } else if (val.isString()) {
        return val.toString();
    }
    return QString();
}

void runInDetachedThread(std::function<void()> fn)
{
    QThread* th = QThread::create(std::move(fn));
    QObject::connect(th, &QThread::finished, th, &QObject::deleteLater);
    th->start();
}

#ifdef Q_OS_WIN
QString escapePsSingle(const QString& s)
{
    QString out = s;
    out.replace(QLatin1Char('\''), QStringLiteral("''"));
    return out;
}

HWND findJlcWindowByProjectHint(const QString& fullPathNoExt, const QString& fallbackName)
{
    struct SearchCtx {
        QString fullPath;
        QString fallback;
        HWND exactFound = nullptr;
        HWND fallbackFound = nullptr;
    } ctx{fullPathNoExt, fallbackName, nullptr, nullptr};

    EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
        if (!IsWindowVisible(hwnd)) return TRUE;
        auto* c = reinterpret_cast<SearchCtx*>(lp);
        wchar_t buf[1024] = {};
        const int len = GetWindowTextW(hwnd, buf, 1023);
        if (len <= 0) return TRUE;
        const QString title = QString::fromWCharArray(buf, len);
        const bool isJlc = title.contains(QStringLiteral("嘉立创"), Qt::CaseInsensitive)
            || title.contains(QStringLiteral("JLCEDA"), Qt::CaseInsensitive)
            || title.contains(QStringLiteral("EasyEDA"), Qt::CaseInsensitive);
        if (!isJlc) return TRUE;

        QString normTitle = title;
        normTitle.replace(QLatin1Char('\\'), QLatin1Char('/'));
        if (!c->fullPath.isEmpty() && normTitle.contains(c->fullPath, Qt::CaseInsensitive)) {
            c->exactFound = hwnd;
            return FALSE; // 精确路径命中，立即返回，避免撞到同名旧工程窗口
        }
        if (!c->fallbackFound && !c->fallback.isEmpty()
            && normTitle.contains(c->fallback, Qt::CaseInsensitive)) {
            c->fallbackFound = hwnd;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.exactFound ? ctx.exactFound : ctx.fallbackFound;
}

void bringWindowToFront(HWND hwnd)
{
    if (!hwnd) return;
    if (IsIconic(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
    } else {
        ShowWindow(hwnd, SW_SHOW);
    }
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd);
}

void wakeChromiumUiaOnHwnd(HWND hwnd)
{
    if (!hwnd) return;
    DWORD_PTR res = 0;
    SendMessageTimeoutW(hwnd, WM_GETOBJECT, 0, static_cast<LPARAM>(OBJID_CLIENT), SMTO_ABORTIFHUNG, 600, &res);
    EnumChildWindows(hwnd, [](HWND ch, LPARAM) -> BOOL {
        DWORD_PTR r = 0;
        SendMessageTimeoutW(ch, WM_GETOBJECT, 0, static_cast<LPARAM>(OBJID_CLIENT), SMTO_ABORTIFHUNG, 600, &r);
        return TRUE;
    }, 0);
}

// 尽力通过 Windows UIA 在嘉立创 3D 预览属性面板同步丝印工艺（彩色丝印 / 标准丝印）
bool trySyncJlc3DSilkViaUia(const QString& fullPathNoExt, const QString& projectHint, bool isColorSilk)
{
    HWND hwnd = nullptr;
    for (int i = 0; i < 12 && !hwnd; ++i) {
        hwnd = findJlcWindowByProjectHint(fullPathNoExt, projectHint);
        if (!hwnd) QThread::msleep(350);
    }
    if (!hwnd) return false;

    // 等待 3D 预览右侧属性面板渲染就绪并唤醒 Chromium UIA 树
    QThread::msleep(1600);
    wakeChromiumUiaOnHwnd(hwnd);
    QThread::msleep(500);

    const QString curLabelZh = isColorSilk ? QStringLiteral("标准丝印") : QStringLiteral("彩色丝印");
    const QString curLabelEn = isColorSilk ? QStringLiteral("Standard Silk Screen") : QStringLiteral("Colorful Silk Screen");
    const QString tgtLabelZh = isColorSilk ? QStringLiteral("彩色丝印") : QStringLiteral("标准丝印");
    const QString tgtLabelEn = isColorSilk ? QStringLiteral("Colorful Silk Screen") : QStringLiteral("Standard Silk Screen");

    const QString script = QStringLiteral(
        "$ErrorActionPreference='SilentlyContinue'\n"
        "Add-Type -AssemblyName UIAutomationClient\n"
        "Add-Type -TypeDefinition '\n"
        "using System; using System.Runtime.InteropServices;\n"
        "public class JlcClick {\n"
        "  [DllImport(\"user32.dll\")] public static extern bool SetCursorPos(int X, int Y);\n"
        "  [DllImport(\"user32.dll\")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, UIntPtr e);\n"
        "  [DllImport(\"user32.dll\")] public static extern bool GetCursorPos(out POINT p);\n"
        "  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X; public int Y; }\n"
        "  public static void ClickAt(int x, int y) {\n"
        "    POINT oldP; GetCursorPos(out oldP);\n"
        "    SetCursorPos(x, y); System.Threading.Thread.Sleep(40);\n"
        "    mouse_event(2, 0, 0, 0, UIntPtr.Zero); System.Threading.Thread.Sleep(30);\n"
        "    mouse_event(4, 0, 0, 0, UIntPtr.Zero); System.Threading.Thread.Sleep(40);\n"
        "    SetCursorPos(oldP.X, oldP.Y);\n"
        "  }\n"
        "}'\n"
        "$root = [System.Windows.Automation.AutomationElement]::FromHandle([IntPtr]::new(%1))\n"
        "if (-not $root) { exit 1 }\n"
        "$all = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)\n"
        "if ($all.Count -lt 30) { exit 2 }\n"
        "# 先关掉可能遮挡的新版本更新提示弹窗\n"
        "foreach ($el in $all) {\n"
        "  if ($el.Current.ControlType.ProgrammaticName -eq 'ControlType.Group' -and $el.Current.Name -match '新版本|下载安装包') {\n"
        "    $btns = $el.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)\n"
        "    foreach ($b in $btns) {\n"
        "      if ($b.Current.ControlType.ProgrammaticName -eq 'ControlType.Button' -and $b.Current.Name -eq '取消') {\n"
        "        $p = $null; if ($b.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }\n"
        "      }\n"
        "    }\n"
        "  }\n"
        "}\n"
        "$drop = $null\n"
        "foreach ($el in $all) {\n"
        "  $nm = $el.Current.Name\n"
        "  if ($nm -eq '%2' -or $nm -eq '%3') {\n"
        "    $r = $el.Current.BoundingRectangle\n"
        "    if ($r.Width -gt 10 -and $r.Height -gt 8) { $drop = $el; break }\n"
        "  }\n"
        "}\n"
        "if (-not $drop) { exit 3 }\n"
        "$p = $null\n"
        "if ($drop.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) {\n"
        "  $p.Invoke()\n"
        "} else {\n"
        "  $r = $drop.Current.BoundingRectangle\n"
        "  [JlcClick]::ClickAt([int]($r.X + $r.Width / 2), [int]($r.Y + $r.Height / 2))\n"
        "}\n"
        "Start-Sleep -Milliseconds 350\n"
        "$all2 = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)\n"
        "foreach ($el in $all2) {\n"
        "  $nm = $el.Current.Name\n"
        "  if ($nm -eq '%4' -or $nm -eq '%5') {\n"
        "    $r = $el.Current.BoundingRectangle\n"
        "    if ($r.Width -gt 10 -and $r.Height -gt 8) {\n"
        "      $p2 = $null\n"
        "      if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p2)) { $p2.Invoke(); Write-Output 'SYNCED'; exit 0 }\n"
        "      if ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$p2)) { $p2.Select(); Write-Output 'SYNCED'; exit 0 }\n"
        "      [JlcClick]::ClickAt([int]($r.X + $r.Width / 2), [int]($r.Y + $r.Height / 2))\n"
        "      Write-Output 'SYNCED'; exit 0\n"
        "    }\n"
        "  }\n"
        "}\n"
        "exit 4\n")
        .arg(QString::number(reinterpret_cast<qulonglong>(hwnd)),
             escapePsSingle(curLabelZh), escapePsSingle(curLabelEn),
             escapePsSingle(tgtLabelZh), escapePsSingle(tgtLabelEn));

    QProcess ps;
    ps.start(QStringLiteral("powershell"), {QStringLiteral("-NoProfile"), QStringLiteral("-Command"), script});
    if (ps.waitForFinished(7500)) {
        const QString out = QString::fromUtf8(ps.readAllStandardOutput());
        return out.contains(QStringLiteral("SYNCED"));
    }
    ps.kill();
    ps.waitForFinished(1000);
    return false;
}

struct JlcPollSnapshot {
    bool confirmedColorSilk = false;
    int progressPercent = -1; // 0..100 若成功读到嘉立创内部进度条/百分比
    QString statusText;       // 嘉立创窗口内读到的实时阶段文字
};

// 尽力通过 Windows UIA 读取嘉立创 EDA 窗口内部进度条/百分比文本，并在需要时自动确认彩色丝印弹窗
JlcPollSnapshot pollJlcWindowProgressAndModals(HWND hwnd, bool autoConfirmColorSilk)
{
    JlcPollSnapshot snap;
    if (!hwnd) return snap;
    wakeChromiumUiaOnHwnd(hwnd);
    const QString script = QStringLiteral(
        "$ErrorActionPreference='SilentlyContinue'\n"
        "Add-Type -AssemblyName UIAutomationClient\n"
        "$root = [System.Windows.Automation.AutomationElement]::FromHandle([IntPtr]::new(%1))\n"
        "if (-not $root) { exit 1 }\n"
        "$all = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)\n"
        "if ($all.Count -lt 15) { exit 2 }\n"
        "$wantConfirm = %2\n"
        "$hasColorModal = $false\n"
        "$bestPct = -1\n"
        "$bestText = ''\n"
        "foreach ($el in $all) {\n"
        "  $ct = $el.Current.ControlType.ProgrammaticName\n"
        "  $nm = $el.Current.Name\n"
        "  # 1. 读取嘉立创内部 ProgressBar 控件实时进度\n"
        "  if ($ct -eq 'ControlType.ProgressBar') {\n"
        "    $rv = $null\n"
        "    if ($el.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$rv)) {\n"
        "      $mx = $rv.Current.Maximum; $mn = $rv.Current.Minimum; $v = $rv.Current.Value\n"
        "      if ($mx -gt $mn) {\n"
        "        $p = [int][Math]::Round((($v - $mn) / ($mx - $mn)) * 100.0)\n"
        "        if ($p -ge 0 -and $p -le 100 -and $p -gt $bestPct) { $bestPct = $p }\n"
        "      }\n"
        "    }\n"
        "    if ($nm -and $nm.Length -lt 80 -and -not $bestText) { $bestText = $nm }\n"
        "  }\n"
        "  # 2. 读取嘉立创进度弹窗/提示条中的百分比与阶段文案\n"
        "  if ($nm -and $nm.Length -lt 100) {\n"
        "    if ($nm -match '(\\d{1,3})\\s*%') {\n"
        "      $p = [int]$Matches[1]\n"
        "      if ($p -ge 0 -and $p -le 100 -and $p -gt $bestPct) { $bestPct = $p }\n"
        "      if ($nm -match '正在|生成|导出|上传|Gerber|制版|打样|处理|加载|打包') { $bestText = $nm }\n"
        "    } elseif (-not $bestText -and $nm -match '正在生成|正在导出|正在上传|正在打包|正在检查|Gerber|生成制造文件') {\n"
        "      $bestText = $nm\n"
        "    }\n"
        "    if ($wantConfirm -and $nm -match '彩色丝印|彩印|colorful silkscreen' -and $nm -match '生成|生产文件|fabrication|对象|objects|图元') {\n"
        "      $hasColorModal = $true\n"
        "    }\n"
        "  }\n"
        "  # 3. 关闭可能挡住焦点的更新提示弹窗\n"
        "  if ($ct -eq 'ControlType.Group' -and $nm -match '新版本|下载安装包') {\n"
        "    $btns = $el.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)\n"
        "    foreach ($b in $btns) {\n"
        "      if ($b.Current.ControlType.ProgrammaticName -eq 'ControlType.Button' -and $b.Current.Name -eq '取消') {\n"
        "        $p = $null; if ($b.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }\n"
        "      }\n"
        "    }\n"
        "  }\n"
        "}\n"
        "if ($bestPct -ge 0 -or $bestText) {\n"
        "  Write-Output (\"JLC_PROG:$bestPct|$bestText\")\n"
        "}\n"
        "if ($wantConfirm -and $hasColorModal) {\n"
        "  foreach ($el in $all) {\n"
        "    $ct = $el.Current.ControlType.ProgrammaticName\n"
        "    $nm = $el.Current.Name\n"
        "    if ($ct -eq 'ControlType.Button' -and ($nm -eq '是' -or $nm -eq 'Yes' -or $nm -eq '确定')) {\n"
        "      $p = $null\n"
        "      if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) {\n"
        "        $p.Invoke()\n"
        "        Write-Output 'CONFIRMED_COLOR_SILK'\n"
        "        break\n"
        "      }\n"
        "    }\n"
        "  }\n"
        "}\n"
        "exit 0\n")
        .arg(QString::number(reinterpret_cast<qulonglong>(hwnd)),
             autoConfirmColorSilk ? QStringLiteral("$true") : QStringLiteral("$false"));

    QProcess ps;
    ps.start(QStringLiteral("powershell"), {QStringLiteral("-NoProfile"), QStringLiteral("-Command"), script});
    if (ps.waitForFinished(3800)) {
        const QString out = QString::fromUtf8(ps.readAllStandardOutput());
        if (out.contains(QStringLiteral("CONFIRMED_COLOR_SILK"))) {
            snap.confirmedColorSilk = true;
        }
        const QRegularExpression re(QStringLiteral("JLC_PROG:(-?\\d+)\\|([^\r\n]*)"));
        const QRegularExpressionMatch m = re.match(out);
        if (m.hasMatch()) {
            const int p = m.captured(1).toInt();
            if (p >= 0 && p <= 100) snap.progressPercent = p;
            snap.statusText = m.captured(2).trimmed();
        }
        return snap;
    }
    ps.kill();
    ps.waitForFinished(400);
    return snap;
}
#endif

} // namespace

QString JlcEdaCli::findExecutable()
{
    if (qEnvironmentVariableIntValue("PCBLG_SIMULATE_NO_JLC_CLI") == 1) {
        return QString();
    }
    for (const QString& name : {QStringLiteral("lceda-pro"), QStringLiteral("easyeda-pro")}) {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty() && QFileInfo::exists(found)) {
            return found;
        }
    }

#ifdef Q_OS_WIN
    const QStringList candidates = {
        QStringLiteral("C:/Program Files/lceda-pro/lceda-pro.exe"),
        QStringLiteral("C:/Program Files (x86)/lceda-pro/lceda-pro.exe"),
        QDir::homePath() + QStringLiteral("/AppData/Local/Programs/lceda-pro/lceda-pro.exe"),
        QStringLiteral("C:/Program Files/easyeda-pro/easyeda-pro.exe"),
        QStringLiteral("C:/Program Files (x86)/easyeda-pro/easyeda-pro.exe"),
        QDir::homePath() + QStringLiteral("/AppData/Local/Programs/easyeda-pro/easyeda-pro.exe")
    };
    for (const QString& path : candidates) {
        if (QFileInfo::exists(path)) return path;
    }
#endif
    return QString();
}

QString JlcEdaCli::officialDownloadUrl()
{
    return AppLang::isEnglish()
        ? QStringLiteral("https://easyeda.com/page/download")
        : QStringLiteral("https://lceda.cn/page/download");
}

void JlcEdaCli::detectModeAsync(QObject* context, std::function<void(const ModeInfo&)> onDone)
{
    QPointer<QObject> guard(context);
    runInDetachedThread([guard, onDone = std::move(onDone)]() mutable {
        ModeInfo info;
        info.exePath = findExecutable();
        if (info.exePath.isEmpty()) {
            info.cliFound = false;
            info.error = AppLang::tr("未找到嘉立创 EDA 专业版客户端（lceda-pro / easyeda-pro）",
                                     "JLCEDA Pro CLI (lceda-pro / easyeda-pro) not found");
        } else {
            info.cliFound = true;
            const CliJsonReply rep = runCliJsonSync(info.exePath, {QStringLiteral("mode"), QStringLiteral("query")}, 4500);
            if (rep.ok) {
                info.bridgeConnected = true;
                info.mode = rep.json.value(QStringLiteral("value")).toObject()
                                .value(QStringLiteral("mode")).toString().trimmed().toUpper();
            } else {
                info.bridgeConnected = false;
                info.error = rep.error;
            }
        }

        if (!guard) return;
        QMetaObject::invokeMethod(guard, [guard, info, onDone = std::move(onDone)]() {
            if (guard && onDone) onDone(info);
        }, Qt::QueuedConnection);
    });
}

void JlcEdaCli::openIn3DPreviewAsync(const QString& exePath,
                                     const QString& eprj3FilePath,
                                     const QString& existingSessionId,
                                     bool isColorSilk,
                                     const QString& maskColorKey,
                                     const QString& surfaceFinishKey,
                                     QObject* context,
                                     std::function<void(int, const QString&)> onProgress,
                                     std::function<void(const ActionResult&)> onDone)
{
    Q_UNUSED(maskColorKey);
    Q_UNUSED(surfaceFinishKey);
    QPointer<QObject> guard(context);
    const QFileInfo fi(eprj3FilePath);
    const QString normPath = QDir::fromNativeSeparators(fi.absoluteFilePath());
    const QString fullPathNoExt = normPath.endsWith(QStringLiteral(".eprj3"), Qt::CaseInsensitive)
        ? normPath.left(normPath.size() - 6)
        : normPath;
    const QString projectHint = fi.completeBaseName();

    auto emitProgress = [guard, onProgress](int pct, const QString& msg) {
        if (!guard || !onProgress) return;
        const int clamped = qBound(0, pct, 100);
        QMetaObject::invokeMethod(guard, [guard, onProgress, clamped, msg]() {
            if (guard && onProgress) onProgress(clamped, msg);
        }, Qt::QueuedConnection);
    };

    runInDetachedThread([exePath, normPath, fullPathNoExt, projectHint, existingSessionId, isColorSilk, guard, emitProgress, onDone = std::move(onDone)]() mutable {
        ActionResult res;
        QString sid = existingSessionId;

        if (sid.isEmpty()) {
            emitProgress(18, AppLang::tr("阶段 1/3：正在通过嘉立创 CLI 导入 .eprj3 工程...",
                                         "Stage 1/3: Opening .eprj3 project in JLCEDA Pro..."));
            const CliJsonReply opened = runCliJsonSync(
                exePath,
                {QStringLiteral("open"), QStringLiteral("--path"), normPath, QStringLiteral("--headless"), QStringLiteral("false")},
                45000);
            if (!opened.ok) {
                res.error = opened.error;
            } else {
                sid = extractSessionId(opened.json);
                if (sid.isEmpty()) {
                    res.error = AppLang::tr("打开工程成功但未获取到会话 ID", "Opened project but did not receive a session ID");
                }
            }
        }

        if (!sid.isEmpty()) {
            emitProgress(52, AppLang::tr("阶段 2/3：工程已载入，正在打开 PCB 并进入 3D 预览...",
                                         "Stage 2/3: Opening PCB document and launching 3D Preview..."));
            const QString jsCode = QStringLiteral(
                "await eda.dmt_Project.waitForReady();"
                "let pcbs = [];"
                "for (let i = 0; i < 30; i++) {"
                "  pcbs = (await eda.dmt_Pcb.getAllPcbsInfo()) || [];"
                "  if (pcbs.length > 0) break;"
                "  await new Promise(r => setTimeout(r, 300));"
                "}"
                "if (!pcbs.length) throw new Error('No PCB document found in project');"
                "const tabId = await eda.dmt_EditorControl.openDocument(pcbs[0].uuid);"
                "await eda.dmt_EditorControl.waitForDocumentReady(tabId);"
                "const previewTab = await eda.dmt_EditorControl.openPcb3DPreview(tabId);"
                "return { tabId, previewTab };");
            const CliJsonReply invoked = runCliJsonSync(
                exePath,
                {QStringLiteral("invoke"), QStringLiteral("--session"), sid,
                 QStringLiteral("--timeout"), QStringLiteral("60000"),
                 QStringLiteral("--code"), jsCode},
                65000);

            if (invoked.ok) {
                res.ok = true;
                res.sessionId = sid;
#ifdef Q_OS_WIN
                if (isColorSilk) {
                    emitProgress(85, AppLang::tr("阶段 3/3：已进入 3D 预览，正在同步切换丝印工艺为「彩色丝印」...",
                                                 "Stage 3/3: Syncing JLCEDA 3D silkscreen mode to Colorful Silk..."));
                    res.silkSyncedIn3D = trySyncJlc3DSilkViaUia(fullPathNoExt, projectHint, true);
                }
#endif
                emitProgress(100, AppLang::tr("已完成 3D 预览加载。", "3D Preview ready."));
            } else {
                res.error = invoked.error;
                if (existingSessionId.isEmpty()) {
                    runCliJsonSync(exePath, {QStringLiteral("session"), QStringLiteral("close"), QStringLiteral("--session"), sid}, 10000);
                }
            }
        }

        if (!guard) return;
        QMetaObject::invokeMethod(guard, [guard, res, onDone = std::move(onDone)]() {
            if (guard && onDone) onDone(res);
        }, Qt::QueuedConnection);
    });
}

void JlcEdaCli::openInPcbEditorAsync(const QString& exePath,
                                     const QString& eprj3FilePath,
                                     const QString& existingSessionId,
                                     QObject* context,
                                     std::function<void(int, const QString&)> onProgress,
                                     std::function<void(const ActionResult&)> onDone)
{
    QPointer<QObject> guard(context);
    const QFileInfo fi(eprj3FilePath);
    const QString normPath = QDir::fromNativeSeparators(fi.absoluteFilePath());
    const QString fullPathNoExt = normPath.endsWith(QStringLiteral(".eprj3"), Qt::CaseInsensitive)
        ? normPath.left(normPath.size() - 6)
        : normPath;
    const QString projectHint = fi.completeBaseName();

    auto emitProgress = [guard, onProgress](int pct, const QString& msg) {
        if (!guard || !onProgress) return;
        const int clamped = qBound(0, pct, 100);
        QMetaObject::invokeMethod(guard, [guard, onProgress, clamped, msg]() {
            if (guard && onProgress) onProgress(clamped, msg);
        }, Qt::QueuedConnection);
    };

    runInDetachedThread([exePath, normPath, fullPathNoExt, projectHint, existingSessionId, guard, emitProgress, onDone = std::move(onDone)]() mutable {
        ActionResult res;
        QString sid = existingSessionId;

        if (sid.isEmpty()) {
            emitProgress(20, AppLang::tr("阶段 1/3：正在通过嘉立创 CLI 导入 .eprj3 工程...",
                                         "Stage 1/3: Opening .eprj3 project in JLCEDA Pro..."));
            const CliJsonReply opened = runCliJsonSync(
                exePath,
                {QStringLiteral("open"), QStringLiteral("--path"), normPath, QStringLiteral("--headless"), QStringLiteral("false")},
                45000);
            if (!opened.ok) {
                res.error = opened.error;
            } else {
                sid = extractSessionId(opened.json);
                if (sid.isEmpty()) {
                    res.error = AppLang::tr("打开工程成功但未获取到会话 ID", "Opened project but did not receive a session ID");
                }
            }
        }

        if (!sid.isEmpty()) {
            emitProgress(58, AppLang::tr("阶段 2/3：正在打开 PCB 编辑器界面...",
                                         "Stage 2/3: Opening PCB editor view..."));
            const QString jsCode = QStringLiteral(
                "await eda.dmt_Project.waitForReady();"
                "let pcbs = [];"
                "for (let i = 0; i < 30; i++) {"
                "  pcbs = (await eda.dmt_Pcb.getAllPcbsInfo()) || [];"
                "  if (pcbs.length > 0) break;"
                "  await new Promise(r => setTimeout(r, 300));"
                "}"
                "if (!pcbs.length) throw new Error('No PCB document found in project');"
                "const tabId = await eda.dmt_EditorControl.openDocument(pcbs[0].uuid);"
                "await eda.dmt_EditorControl.waitForDocumentReady(tabId);"
                "return { tabId };");
            const CliJsonReply invoked = runCliJsonSync(
                exePath,
                {QStringLiteral("invoke"), QStringLiteral("--session"), sid,
                 QStringLiteral("--timeout"), QStringLiteral("75000"),
                 QStringLiteral("--code"), jsCode},
                80000);

            if (invoked.ok) {
                res.ok = true;
                res.sessionId = sid;
                emitProgress(90, AppLang::tr("阶段 3/3：正在将嘉立创 EDA 窗口置顶到前台...",
                                             "Stage 3/3: Bringing JLCEDA Pro window to the front..."));
#ifdef Q_OS_WIN
                HWND hwnd = nullptr;
                for (int i = 0; i < 8 && !hwnd; ++i) {
                    hwnd = findJlcWindowByProjectHint(fullPathNoExt, projectHint);
                    if (!hwnd) QThread::msleep(250);
                }
                if (hwnd) {
                    bringWindowToFront(hwnd);
                }
#endif
                emitProgress(100, AppLang::tr("已在嘉立创 EDA 中打开 PCB 界面。", "PCB editor view ready in JLCEDA Pro."));
            } else {
                res.error = invoked.error;
                if (existingSessionId.isEmpty()) {
                    runCliJsonSync(exePath, {QStringLiteral("session"), QStringLiteral("close"), QStringLiteral("--session"), sid}, 10000);
                }
            }
        }

        if (!guard) return;
        QMetaObject::invokeMethod(guard, [guard, res, onDone = std::move(onDone)]() {
            if (guard && onDone) onDone(res);
        }, Qt::QueuedConnection);
    });
}

void JlcEdaCli::orderPcbOneClickAsync(const QString& exePath,
                                      const QString& eprj3FilePath,
                                      const QString& existingSessionId,
                                      bool isColorSilk,
                                      QObject* context,
                                      std::function<void(int, const QString&)> onProgress,
                                      std::function<void(const ActionResult&)> onDone)
{
    QPointer<QObject> guard(context);
    const QFileInfo fi(eprj3FilePath);
    const QString normPath = QDir::fromNativeSeparators(fi.absoluteFilePath());
    const QString fullPathNoExt = normPath.endsWith(QStringLiteral(".eprj3"), Qt::CaseInsensitive)
        ? normPath.left(normPath.size() - 6)
        : normPath;
    const QString projectHint = fi.completeBaseName();

    auto emitProgress = [guard, onProgress](int pct, const QString& msg) {
        if (!guard || !onProgress) return;
        const int clamped = qBound(0, pct, 100);
        QMetaObject::invokeMethod(guard, [guard, onProgress, clamped, msg]() {
            if (guard && onProgress) onProgress(clamped, msg);
        }, Qt::QueuedConnection);
    };

    runInDetachedThread([exePath, normPath, fullPathNoExt, projectHint, existingSessionId, isColorSilk, guard, emitProgress, onDone = std::move(onDone)]() mutable {
        ActionResult res;
        bool switchedFromOffline = false;

        // 阶段 1：检测并按需切换半离线模式
        emitProgress(8, AppLang::tr("阶段 1/4：正在检测嘉立创 EDA 客户端运行模式...",
                                    "Stage 1/4: Checking JLCEDA Pro client mode..."));
        const CliJsonReply modeRep = runCliJsonSync(exePath, {QStringLiteral("mode"), QStringLiteral("query")}, 4500);
        const QString origMode = modeRep.ok
            ? modeRep.json.value(QStringLiteral("value")).toObject().value(QStringLiteral("mode")).toString().trimmed().toUpper()
            : QString();

        if (origMode == QStringLiteral("OFFLINE")) {
            emitProgress(14, AppLang::tr("阶段 1/4：当前为纯离线模式，正在自动切换至半离线模式以获取在线下单页...",
                                         "Stage 1/4: Switching from OFFLINE to HALF_OFFLINE mode..."));
            const CliJsonReply sw = runCliJsonSync(
                exePath,
                {QStringLiteral("mode"), QStringLiteral("switch"), QStringLiteral("--target"), QStringLiteral("half_offline")},
                5000);
            if (sw.ok) {
                switchedFromOffline = true;
                res.switchedModeForOrder = true;
            }
        }

        // 阶段 2：复用或创建嘉立创 EDA 会话加载工程
        QString sid = existingSessionId;
        bool createdOwnSession = false;
        if (sid.isEmpty()) {
            const bool useHeadless = !isColorSilk;
            emitProgress(22, useHeadless
                ? AppLang::tr("阶段 2/4：正在后台打开嘉立创会话并载入 .eprj3 工程...",
                              "Stage 2/4: Loading .eprj3 project headlessly in JLCEDA Pro...")
                : AppLang::tr("阶段 2/4：正在打开嘉立创工程（彩色丝印需确认生成彩印制造文件）...",
                              "Stage 2/4: Opening project in JLCEDA Pro for Color Silkscreen fabrication..."));
            const CliJsonReply opened = runCliJsonSync(
                exePath,
                {QStringLiteral("open"), QStringLiteral("--path"), normPath,
                 QStringLiteral("--headless"), useHeadless ? QStringLiteral("true") : QStringLiteral("false")},
                45000);
            if (!opened.ok) {
                res.error = opened.error;
            } else {
                sid = extractSessionId(opened.json);
                createdOwnSession = !sid.isEmpty();
                if (sid.isEmpty()) {
                    res.error = AppLang::tr("加载工程失败（未返回会话 ID）", "Failed to obtain session ID");
                }
            }
        } else {
            emitProgress(26, AppLang::tr("阶段 2/4：已复用当前嘉立创 EDA 工程会话，准备打开 PCB 文档...",
                                         "Stage 2/4: Reusing active JLCEDA session..."));
        }

        // 阶段 3：单独等待工程索引与打开 PCB 文档（独立超时预算，绝不挤占 Gerber 生成时间）
        bool docReady = false;
        if (!sid.isEmpty()) {
            emitProgress(36, AppLang::tr("阶段 3/4：正在加载 PCB 图层并等待嘉立创编辑器就绪...",
                                         "Stage 3/4: Opening PCB document and waiting for editor ready..."));
            const QString jsOpenDoc = QStringLiteral(
                "await eda.dmt_Project.waitForReady();"
                "let pcbs = [];"
                "for (let i = 0; i < 30; i++) {"
                "  pcbs = (await eda.dmt_Pcb.getAllPcbsInfo()) || [];"
                "  if (pcbs.length > 0) break;"
                "  await new Promise(r => setTimeout(r, 300));"
                "}"
                "if (!pcbs.length) throw new Error('No PCB document found in project');"
                "const tabId = await eda.dmt_EditorControl.openDocument(pcbs[0].uuid);"
                "await eda.dmt_EditorControl.waitForDocumentReady(tabId);"
                "return { tabId };");
            const CliJsonReply openDocRep = runCliJsonSync(
                exePath,
                {QStringLiteral("invoke"), QStringLiteral("--session"), sid,
                 QStringLiteral("--timeout"), QStringLiteral("75000"),
                 QStringLiteral("--code"), jsOpenDoc},
                80000);
            if (openDocRep.ok) {
                docReady = true;
            } else {
                res.error = openDocRep.error;
            }
        }

        // 阶段 4：调用嘉立创原生 Gerber 生成与下单页 URL 接口 + 后台读取嘉立创进度条/弹窗
        if (!sid.isEmpty() && docReady) {
#ifdef Q_OS_WIN
            // 彩色丝印模式下，嘉立创会弹出「是否生成彩色丝印生产文件」确认框：
            // 按完整工程路径精准匹配该窗口并自动还原置顶到前台，确保用户能立即看到并点击「是」
            if (isColorSilk) {
                HWND hwndNow = findJlcWindowByProjectHint(fullPathNoExt, projectHint);
                if (hwndNow) {
                    bringWindowToFront(hwndNow);
                }
            }
#endif
            emitProgress(52, isColorSilk
                ? AppLang::tr("阶段 4/4：已将嘉立创 EDA 窗口还原置顶！请在嘉立创弹出的彩色丝印确认框中手动点击【是】以继续生成下单页...",
                              "Stage 4/4: JLCEDA Pro window brought to front! Please manually click 'Yes' on the Colorful Silkscreen prompt...")
                : AppLang::tr("阶段 4/4：正在生成 Gerber 制版文件并获取嘉立创在线下单页...",
                              "Stage 4/4: Generating Gerber fabrication files & requesting JLCPCB order URL..."));

            auto stopWatcher = std::make_shared<std::atomic<bool>>(false);
            auto autoConfirmed = std::make_shared<std::atomic<bool>>(false);
            const bool hasVisibleWin = isColorSilk || !existingSessionId.isEmpty();

            QThread* watcherThread = QThread::create([fullPathNoExt, projectHint, isColorSilk, hasVisibleWin, stopWatcher, autoConfirmed, emitProgress]() {
                QElapsedTimer timer;
                timer.start();
                int lastPct = 52;
                int pollIdx = 0;
                bool ensuredForeground = false;
                while (!stopWatcher->load()) {
                    QThread::msleep(pollIdx == 0 ? 900 : 1200);
                    ++pollIdx;
                    if (stopWatcher->load()) break;

                    const int elapsedSec = int(timer.elapsed() / 1000);
                    int reportedPct = -1;
                    QString reportedStage;
#ifdef Q_OS_WIN
                    if (hasVisibleWin) {
                        HWND hwnd = findJlcWindowByProjectHint(fullPathNoExt, projectHint);
                        if (hwnd) {
                            if (isColorSilk && !ensuredForeground) {
                                bringWindowToFront(hwnd);
                                ensuredForeground = true;
                            }
                            const JlcPollSnapshot snap = pollJlcWindowProgressAndModals(
                                hwnd, isColorSilk && !autoConfirmed->load());
                            if (snap.confirmedColorSilk) {
                                autoConfirmed->store(true);
                            }
                            if (snap.progressPercent >= 0) {
                                reportedPct = 52 + int(std::round(double(snap.progressPercent) * 0.43));
                            }
                            if (!snap.statusText.isEmpty()) {
                                reportedStage = snap.statusText;
                            }
                        }
                    }
#endif
                    if (stopWatcher->load()) break;

                    // 若读到嘉立创内部进度条则直接使用真实百分比；否则按平滑阶段曲线推进（52% -> 94%）
                    int nextPct = reportedPct;
                    if (nextPct < 0) {
                        const double frac = 1.0 - std::exp(-double(elapsedSec) / 26.0);
                        nextPct = 52 + int(std::round(42.0 * frac));
                    }
                    if (nextPct > lastPct) lastPct = qMin(95, nextPct);

                    QString msg;
                    if (reportedPct >= 0) {
                        const int jlcPct = qBound(0, int(std::round((reportedPct - 52) / 0.43)), 100);
                        msg = reportedStage.isEmpty()
                            ? AppLang::tr("阶段 4/4：嘉立创内部进度 %1%（正在生成并上传 Gerber，已耗时 %2 秒）...",
                                          "Stage 4/4: JLCEDA progress %1% (generating & uploading Gerber, %2s)...")
                                  .arg(jlcPct).arg(elapsedSec)
                            : AppLang::tr("阶段 4/4：嘉立创进度 %1% · %2（已耗时 %3 秒）",
                                          "Stage 4/4: JLCEDA %1% · %2 (%3s)")
                                  .arg(jlcPct).arg(reportedStage).arg(elapsedSec);
                    } else if (isColorSilk && !autoConfirmed->load()) {
                        msg = AppLang::tr("阶段 4/4：请在已置顶的嘉立创 EDA 窗口中手动点击【是】确认生成彩色丝印（点击后将自动跳转下单页，已耗时 %1 秒）...",
                                          "Stage 4/4: Please click 'Yes' in the JLCEDA Pro window to confirm Colorful Silkscreen (%1s)...").arg(elapsedSec);
                    } else if (!reportedStage.isEmpty()) {
                        msg = AppLang::tr("阶段 4/4：%1（已耗时 %2 秒）", "Stage 4/4: %1 (%2s)")
                            .arg(reportedStage).arg(elapsedSec);
                    } else if (elapsedSec < 8) {
                        msg = AppLang::tr("阶段 4/4：正在生成 Gerber 矢量制版图层（已耗时 %1 秒）...",
                                          "Stage 4/4: Generating Gerber vector layers (%1s)...").arg(elapsedSec);
                    } else if (elapsedSec < 24) {
                        msg = AppLang::tr("阶段 4/4：正在打包校验制版文件并请求下单接口（已耗时 %1 秒）...",
                                          "Stage 4/4: Packaging fabrication files & requesting order API (%1s)...").arg(elapsedSec);
                    } else {
                        msg = AppLang::tr("阶段 4/4：图层较精细，嘉立创正在完成 Gerber 打包上传（已耗时 %1 秒，请稍候）...",
                                          "Stage 4/4: Complex artwork — JLCEDA is finishing Gerber upload (%1s)...").arg(elapsedSec);
                    }
                    emitProgress(lastPct, msg);
                }
            });
            watcherThread->start();

            const QString jsOrder = QStringLiteral(
                "let orderUrl = await eda.pcb_ManufactureData.getPcbOrderUrl();"
                "if (!orderUrl || typeof orderUrl !== 'string') {"
                "  await new Promise(r => setTimeout(r, 800));"
                "  orderUrl = await eda.pcb_ManufactureData.getPcbOrderUrl();"
                "}"
                "if (!orderUrl || typeof orderUrl !== 'string') {"
                "  throw new Error('未能获取在线 PCB 下单页链接（请确认嘉立创 EDA 已登录且网络连接正常）');"
                "}"
                "return { orderUrl };");
            const CliJsonReply invoked = runCliJsonSync(
                exePath,
                {QStringLiteral("invoke"), QStringLiteral("--session"), sid,
                 QStringLiteral("--timeout"), QStringLiteral("300000"),
                 QStringLiteral("--code"), jsOrder},
                308000);

            stopWatcher->store(true);
            if (watcherThread) {
                // 单轮最坏耗时 = msleep(1200) + UIA 轮询 waitForFinished(3800) + kill 等待(400) ≈ 5.4s，
                // 固定等 5s 会在慢机器上超时后删除仍在运行的 QThread 导致进程 abort；这里等到线程真正退出。
                watcherThread->wait();
                delete watcherThread;
                watcherThread = nullptr;
            }
            res.autoConfirmedColorSilk = autoConfirmed->load();

            if (invoked.ok) {
                const QString url = invoked.json.value(QStringLiteral("value")).toObject()
                                        .value(QStringLiteral("orderUrl")).toString().trimmed();
                if (!url.isEmpty()) {
                    res.ok = true;
                    res.orderUrl = url;
                    res.sessionId = existingSessionId;
                    emitProgress(100, AppLang::tr("已完成！正在打开嘉立创在线 PCB 下单网页...",
                                                  "Done! Opening JLCPCB online order page..."));
                } else {
                    res.error = AppLang::tr("嘉立创接口未返回有效下单 URL（请确认嘉立创 EDA 已登录且网络畅通）",
                                            "No order URL returned (please ensure JLCEDA Pro is signed in and online)");
                }
            } else {
                res.error = invoked.error;
            }
        }

        // 仅销毁本次新建的临时会话；若复用的是用户的 3D 可见窗口则保留不动
        if (!sid.isEmpty() && createdOwnSession) {
            runCliJsonSync(exePath, {QStringLiteral("session"), QStringLiteral("close"),
                                     QStringLiteral("--session"), sid,
                                     QStringLiteral("--destroy"), QStringLiteral("true")}, 15000);
        }

        // 若之前是从纯离线模式临时切换过来的，完成后自动恢复回纯离线模式
        if (switchedFromOffline) {
            runCliJsonSync(
                exePath,
                {QStringLiteral("mode"), QStringLiteral("switch"), QStringLiteral("--target"), QStringLiteral("offline")},
                5000);
        }

        if (!guard) return;
        QMetaObject::invokeMethod(guard, [guard, res, onDone = std::move(onDone)]() {
            if (guard && onDone) onDone(res);
        }, Qt::QueuedConnection);
    });
}

void JlcEdaCli::buildDriverCircuitInEdaAsync(const QString& exePath,
                                             const QJsonObject& designPayload,
                                             bool keepWindowOpen,
                                             QObject* context,
                                             std::function<void(int, const QString&)> onProgress,
                                             std::function<void(const DriverEdaResult&)> onDone)
{
    QPointer<QObject> guard(context);
    runInDetachedThread([exePath, designPayload, keepWindowOpen, guard, onProgress = std::move(onProgress), onDone = std::move(onDone)]() mutable {
        auto emitProgress = [&](int pct, const QString& msg) {
            if (!guard || !onProgress) return;
            QMetaObject::invokeMethod(guard, [guard, pct, msg, onProgress]() {
                if (guard && onProgress) onProgress(pct, msg);
            }, Qt::QueuedConnection);
        };

        DriverEdaResult res;
        emitProgress(5, AppLang::tr("阶段 1/5：正在连接嘉立创 EDA 专业版并打开工作会话...",
                                    "Stage 1/5: Connecting to JLCEDA Pro and opening session..."));

        QStringList openArgs{QStringLiteral("open")};
        if (!keepWindowOpen) {
            openArgs << QStringLiteral("--headless") << QStringLiteral("true");
        }
        const CliJsonReply openRep = runCliJsonSync(exePath, openArgs, 45000);
        if (!openRep.ok) {
            res.error = openRep.error.isEmpty()
                ? AppLang::tr("无法打开嘉立创 EDA 会话，请确认已打开嘉立创 EDA 专业版且处于半离线或离线模式。",
                              "Failed to open JLCEDA Pro session. Ensure JLCEDA Pro is running in HALF_OFFLINE or OFFLINE mode.")
                : openRep.error;
            if (guard && onDone) {
                QMetaObject::invokeMethod(guard, [guard, res, onDone = std::move(onDone)]() {
                    if (guard && onDone) onDone(res);
                }, Qt::QueuedConnection);
            }
            return;
        }
        const QString sid = extractSessionId(openRep.json);
        if (sid.isEmpty()) {
            res.error = AppLang::tr("嘉立创 EDA 未返回有效会话 ID。", "JLCEDA Pro returned empty session ID.");
            if (guard && onDone) {
                QMetaObject::invokeMethod(guard, [guard, res, onDone = std::move(onDone)]() {
                    if (guard && onDone) onDone(res);
                }, Qt::QueuedConnection);
            }
            return;
        }

        emitProgress(18, AppLang::tr("阶段 2/5：正在准备真实立创器件库查询与原理图/PCB 自动构建脚本...",
                                     "Stage 2/5: Preparing LCSC device lookup & schematic/PCB builder script..."));

        QTemporaryDir tmpDir;
        if (!tmpDir.isValid()) {
            res.error = AppLang::tr("无法创建临时脚本目录。", "Cannot create temporary script directory.");
        } else {
            const QString jsPath = tmpDir.filePath(QStringLiteral("pcblg_build_driver.js"));
            const QByteArray payloadBytes = QJsonDocument(designPayload).toJson(QJsonDocument::Compact);

            static const char* kBuilderBody = R"PCBLG_JS(
const MM2MIL = 39.37007874;
// 1. 等待系统器件库列表冷启动就绪（半离线模式通常 1~3 秒内完成）
for (let i = 0; i < 16; i++) {
  try {
    const p = await eda.lib_Device.search('0805 10K', undefined, undefined, undefined, 1, 1);
    if (p) break;
  } catch (e) {}
  await new Promise(r => setTimeout(r, 400));
}
const sysLib = await eda.lib_LibrariesList.getSystemLibraryUuid();

// 2. 新建真实 .eprj3 工程 + 原理图 + PCB + 板子关联
const projTitle = (DESIGN.projectName || 'PCB_Backlight_Driver') + '_' + String(Date.now()).slice(-4);
const pUuid = await eda.dmt_Project.createProject(projTitle);
if (!pUuid) throw new Error('创建嘉立创工程失败（请确认处于半离线或离线模式）');
await eda.dmt_Project.openProject(pUuid);
await eda.dmt_Project.waitForReady(pUuid);

const schUuid = await eda.dmt_Schematic.createSchematic();
await eda.dmt_Project.waitForReady(pUuid);
const pcbUuid = await eda.dmt_Pcb.createPcb();
await eda.dmt_Project.waitForReady(pUuid);
const boardName = await eda.dmt_Board.createBoard(schUuid, pcbUuid);
await eda.dmt_Project.waitForReady(pUuid);

let schInfo = await eda.dmt_Schematic.getSchematicInfo(schUuid);
if (!schInfo) {
  const allSch = await eda.dmt_Schematic.getAllSchematicsInfo();
  schInfo = allSch && allSch[0];
}
if (!schInfo || !schInfo.page || !schInfo.page.length) {
  throw new Error('未能获取新建工程的原理图图页');
}
const page = schInfo.page[0];
const id3 = { projectId: pUuid, schematicName: schInfo.name, pageName: page.name };

// 3. 缓存解析真实立创标准器件
const devCache = new Map();
const missingDevices = [];

async function lookupByLcsc(cid) {
  if (!cid || !/^C\d+$/i.test(cid)) return null;
  if (devCache.has(cid)) return devCache.get(cid);
  try {
    let d = await eda.lib_Device.getByLcscIds(cid);
    if (Array.isArray(d)) d = d[0];
    if (!d) {
      const s = await eda.lib_Device.searchByProperties({ supplierId: cid }, undefined, undefined, undefined, 2, 1);
      if (Array.isArray(s) && s.length) d = s[0];
    }
    if (d) { devCache.set(cid, d); return d; }
  } catch (e) {}
  return null;
}

async function resolveDevice(c) {
  let d = await lookupByLcsc(c.lcscPart);
  if (d) return d;
  const cacheKey = c.category + '|' + c.footprint + '|' + c.value;
  if (devCache.has(cacheKey)) return devCache.get(cacheKey);
  if (c.category === 'Resistor') {
    const pkg = c.footprint.replace(/^R/i, '');
    try {
      const s = await eda.lib_Device.search(pkg + ' ' + c.value + ' 1%', undefined, undefined, undefined, 3, 1);
      if (Array.isArray(s) && s.length) d = s[0];
    } catch (e) {}
    if (!d) {
      const fallback = (pkg === '0603') ? 'C22775' : (pkg === '1206' ? 'C325893' : 'C17408');
      d = await lookupByLcsc(fallback);
    }
  } else if (c.category === 'Capacitor') {
    const pkg = c.footprint.replace(/^C/i, '');
    const fallback = (pkg === '0603') ? 'C14663' : 'C49678';
    d = await lookupByLcsc(fallback);
  } else if (c.category === 'Filament' || c.value === 'BAT_PADS_2P') {
    d = await lookupByLcsc('C295747');
  } else if (c.category === 'LED') {
    d = await lookupByLcsc('C34499');
  }
  if (d) devCache.set(cacheKey, d);
  else missingDevices.push(c.refDes + ':' + (c.lcscPart || c.value));
  return d;
}

// 4. 分区排布原理图坐标（电源区 / 控制区 / 并联 LED+限流电阻阵列）
const comps = (DESIGN.components || []).filter(c => c.category !== 'Standoff' && c.category !== 'TouchPad');
const powerComps = [];
const ctrlComps = [];
const ledMap = new Map();
const ledResMap = new Map();
const ledOrder = [];

for (const c of comps) {
  if (c.category === 'LED' || c.category === 'Filament') {
    ledMap.set(c.refDes, c);
    ledOrder.push(c.refDes);
  } else if (c.category === 'Resistor' && c.pins && c.pins.length && String(c.pins[0].net || '').startsWith('N_LED_')) {
    const idx = String(c.pins[0].net).replace('N_LED_', '');
    ledResMap.set('D' + idx, c);
  } else if (c.refDes === 'J1' || c.refDes === 'J2' || c.refDes === 'U1' || c.refDes === 'Q2'
             || c.value === '5.1k' || c.value === '2k' || c.value === '10uF' || c.value === 'DW01A') {
    powerComps.push(c);
  } else {
    ctrlComps.push(c);
  }
}

const schPos = new Map();
powerComps.forEach((c, idx) => {
  const col = idx % 4;
  const row = Math.floor(idx / 4);
  schPos.set(c.refDes, { x: 180 + col * 200, y: 920 - row * 190 });
});
ctrlComps.forEach((c, idx) => {
  const col = idx % 3;
  const row = Math.floor(idx / 3);
  schPos.set(c.refDes, { x: 1050 + col * 200, y: 920 - row * 190 });
});
ledOrder.forEach((dRef, idx) => {
  const col = idx % 6;
  const row = Math.floor(idx / 6);
  const bx = 180 + col * 220;
  const by = 480 - row * 260;
  schPos.set(dRef, { x: bx, y: by });
  const rComp = ledResMap.get(dRef);
  if (rComp) schPos.set(rComp.refDes, { x: bx, y: by - 110 });
});

function matchPinNet(c, pin) {
  const pNum = String(pin.pinNumber || '').trim();
  const pNam = String(pin.pinName || '').trim().toUpperCase();
  const cPins = c.pins || [];
  // 先按引脚号精确匹配
  for (const cp of cPins) {
    if (String(cp.pin || '').trim() === pNum) return cp.net || '';
  }
  // 常见电源/地与芯片引脚名匹配
  if (pNam === 'GND' || pNam === 'VSS' || pNam === 'VS' || pNam === 'EP' || pNam === 'EH' || pNum === '0') {
    if (c.value === 'DW01A' && pNam === 'GND') return 'B_MINUS';
    return 'GND';
  }
  if (pNam === 'B12' || pNam === 'A12') return 'GND';
  if (pNam === 'B9' || pNam === 'A9' || pNam === 'VBUS') return 'VBUS';
  if (pNam === 'A5' || pNam === 'CC1') return 'CC1';
  if (pNam === 'B5' || pNam === 'CC2') return 'CC2';
  for (const cp of cPins) {
    if (String(cp.name || '').trim().toUpperCase() === pNam && cp.net) return cp.net;
  }
  // 双端阻容/LED 按 1/A/+ -> pins[0], 2/K/- -> pins[1]
  if (cPins.length >= 2) {
    if (pNum === '1' || pNam === 'A' || pNam === '+') return cPins[0].net || '';
    if (pNum === '2' || pNam === 'K' || pNam === '-') return cPins[1].net || '';
  }
  return '';
}

let schPlacedCount = 0;
const powerNets = new Set(['VBUS', 'VBAT', 'VCC_SW']);
const gndNets = new Set(['GND']);

for (const c of comps) {
  const d = await resolveDevice(c);
  if (!d) continue;
  const pos = schPos.get(c.refDes) || { x: 200, y: 200 };
  const addRes = await eda.sch_SourcePrimitiveComponent.add({
    ...id3,
    libraryUuid: d.libraryUuid || sysLib,
    name: d.name,
    x: pos.x,
    y: pos.y,
    designator: c.refDes
  });
  if (!addRes || !addRes.ok) continue;
  schPlacedCount++;

  const pg = await eda.sch_SourcePin.getGeometry({ ...id3, primitiveId: addRes.value.primitiveId });
  if (!pg || !pg.ok || !Array.isArray(pg.value)) continue;

  const seenPinCoords = new Set();
  for (const pin of pg.value) {
    const key = Math.round(pin.x) + ',' + Math.round(pin.y);
    if (seenPinCoords.has(key)) continue;
    seenPinCoords.add(key);

    const net = matchPinNet(c, pin);
    if (!net) continue;

    const side = String(pin.side || 'right').toLowerCase();
    const stub = 25;
    let x1 = pin.x, y1 = pin.y;
    if (side === 'left') x1 -= stub;
    else if (side === 'right') x1 += stub;
    else if (side === 'top') y1 += stub;
    else y1 -= stub;

    if (powerNets.has(net)) {
      const yUp = (side === 'top') ? y1 : (y1 + 15);
      const pts = (side === 'top') ? [[pin.x, pin.y], [x1, y1]] : [[pin.x, pin.y], [x1, y1], [x1, yUp]];
      await eda.sch_SourcePrimitiveWire.add({ ...id3, line: pts, net });
      await eda.sch_SourcePrimitiveComponent.addNetFlag({ ...id3, type: 'Power', net, x: x1, y: yUp, rotation: 0 });
    } else if (gndNets.has(net)) {
      const yDn = (side === 'bottom') ? y1 : (y1 - 15);
      const pts = (side === 'bottom') ? [[pin.x, pin.y], [x1, y1]] : [[pin.x, pin.y], [x1, y1], [x1, yDn]];
      await eda.sch_SourcePrimitiveWire.add({ ...id3, line: pts, net: 'GND' });
      await eda.sch_SourcePrimitiveComponent.addNetFlag({ ...id3, type: 'Ground', net: 'GND', x: x1, y: yDn, rotation: 0 });
    } else {
      await eda.sch_SourcePrimitiveWire.add({ ...id3, line: [[pin.x, pin.y], [x1, y1]], net });
      await eda.sch_SourcePrimitiveAttribute.addNetLabel({ ...id3, net, x: x1, y: y1, rotation: 0 });
    }
  }
}

await eda.sch_SourceDocument.waitForPersistReady({ projectId: pUuid });

// 打开真实原理图标签页
const schTab = await eda.dmt_EditorControl.openDocument(page.uuid);
if (schTab) await eda.dmt_EditorControl.waitForDocumentReady(schTab).catch(() => {});

// 5. 打开 PCB 并从原理图全量无弹窗同步真实封装与网表
const pcbTab = await eda.dmt_EditorControl.openDocument(pcbUuid);
if (pcbTab) await eda.dmt_EditorControl.waitForDocumentReady(pcbTab);
const importedToPcb = !!(await eda.pcb_Document.importChanges(schUuid, true));

// 6. 绘制精确驱动板外轮廓（BOARD_OUTLINE = 11）与铜柱定位孔（MULTI = 12）
const bW = DESIGN.boardWidthMm || 85.6;
const bH = DESIGN.boardHeightMm || 54.0;
let outlineCreated = false;
try {
  const pts = DESIGN.outlinePointsMm || [];
  let polyArr = [];
  if (pts.length >= 3) {
    polyArr.push(pts[0][0] * MM2MIL, (bH - pts[0][1]) * MM2MIL, 'L');
    for (let i = 1; i < pts.length; i++) {
      polyArr.push(pts[i][0] * MM2MIL, (bH - pts[i][1]) * MM2MIL);
    }
    polyArr.push(pts[0][0] * MM2MIL, (bH - pts[0][1]) * MM2MIL);
  } else {
    polyArr = [0, 0, 'L', bW * MM2MIL, 0, bW * MM2MIL, bH * MM2MIL, 0, bH * MM2MIL, 0, 0];
  }
  const poly = eda.pcb_MathPolygon.createPolygon(polyArr);
  const ol = await eda.pcb_PrimitivePolyline.create('', 11, poly, 8, false);
  outlineCreated = !!ol;
} catch (e) {}

let standoffHolesCreated = 0;
for (const c of (DESIGN.components || [])) {
  if (c.category === 'Standoff') {
    try {
      const drill = (c.pins && c.pins[0] && c.pins[0].drillMm) ? c.pins[0].drillMm : 2.2;
      const outer = c.bodyWidthMm || 4.6;
      const h = await eda.pcb_PrimitivePad.create(
        12, c.refDes, c.xMm * MM2MIL, (bH - c.yMm) * MM2MIL, 0,
        ['ELLIPSE', outer * MM2MIL, outer * MM2MIL], 'GND', ['ROUND', drill * MM2MIL], 0, 0, 0, true
      );
      if (h) standoffHolesCreated++;
    } catch (e) {}
  } else if (c.category === 'TouchPad') {
    try {
      await eda.pcb_PrimitivePad.create(
        2, c.refDes, c.xMm * MM2MIL, (bH - c.yMm) * MM2MIL, 0,
        ['RECT', (c.bodyWidthMm || 10) * MM2MIL, (c.bodyHeightMm || 10) * MM2MIL], 'TOUCH_IN', null
      );
    } catch (e) {}
  }
}

// 7. 将同步到 PCB 的所有真实立创封装精准摆放到物理坐标（Top=光源朝艺术板，Bottom=驱动电路）
const compByRef = new Map();
for (const c of (DESIGN.components || [])) compByRef.set(c.refDes, c);
const pcbComps = await eda.pcb_PrimitiveComponent.getAll();
let pcbMovedCount = 0;
for (const pc of (pcbComps || [])) {
  const ref = pc.getState_Designator();
  const spec = compByRef.get(ref);
  if (!spec) continue;
  const layer = (spec.side === 'Top') ? 1 : 2;
  try {
    await eda.pcb_PrimitiveComponent.modify(pc.getState_PrimitiveId(), {
      x: spec.xMm * MM2MIL,
      y: (bH - spec.yMm) * MM2MIL,
      layer,
      rotation: spec.rotationDeg || 0
    });
    pcbMovedCount++;
  } catch (e) {}
}

await eda.pcb_Document.save();
const finalPcbComps = await eda.pcb_PrimitiveComponent.getAll();
const livePcbComponents = [];
for (const pc of (finalPcbComps || [])) {
  try {
    const ref = pc.getState_Designator();
    if (!ref) continue;
    const xMil = Number(pc.getState_X());
    const yMil = Number(pc.getState_Y());
    const layer = Number(pc.getState_Layer());
    const rot = Number(pc.getState_Rotation() || 0);
    livePcbComponents.push({
      refDes: ref,
      xMm: Number((xMil / MM2MIL).toFixed(3)),
      yMm: Number((bH - yMil / MM2MIL).toFixed(3)),
      side: (layer === 1) ? 'Top' : 'Bottom',
      rotationDeg: Number(rot.toFixed(1))
    });
  } catch (e) {}
}
return {
  projectUuid: pUuid,
  projectName: projTitle,
  boardName,
  schPlacedCount,
  pcbMovedCount,
  importedToPcb,
  outlineCreated,
  standoffHolesCreated,
  missingDevices,
  livePcbComponents
};
)PCBLG_JS";

            QFile f(jsPath);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                res.error = AppLang::tr("无法写入临时构建脚本。", "Cannot write temporary builder script.");
            } else {
                f.write("const DESIGN = ");
                f.write(payloadBytes);
                f.write(";\n");
                f.write(kBuilderBody);
                f.close();

                emitProgress(35, AppLang::tr("阶段 3/5：正在嘉立创 EDA 中创建工程、放置真实立创原理图符号并自动连线标网...",
                                             "Stage 3/5: Creating project, placing real LCSC symbols & wiring schematic..."));

                const CliJsonReply invRep = runCliJsonSync(
                    exePath,
                    {QStringLiteral("invoke"), QStringLiteral("--session"), sid,
                     QStringLiteral("--timeout"), QStringLiteral("180000"),
                     QStringLiteral("--code-file"), jsPath},
                    190000);

                if (invRep.ok) {
                    const QJsonObject val = invRep.json.value(QStringLiteral("value")).toObject();
                    res.ok = true;
                    res.projectUuid = val.value(QStringLiteral("projectUuid")).toString();
                    res.projectName = val.value(QStringLiteral("projectName")).toString();
                    res.boardName = val.value(QStringLiteral("boardName")).toString();
                    res.schPlacedCount = val.value(QStringLiteral("schPlacedCount")).toInt();
                    res.pcbMovedCount = val.value(QStringLiteral("pcbMovedCount")).toInt();
                    res.importedToPcb = val.value(QStringLiteral("importedToPcb")).toBool();
                    res.outlineCreated = val.value(QStringLiteral("outlineCreated")).toBool();
                    res.standoffHolesCreated = val.value(QStringLiteral("standoffHolesCreated")).toInt();
                    res.livePcbComponents = val.value(QStringLiteral("livePcbComponents")).toArray();
                    if (keepWindowOpen) {
                        res.sessionId = sid;
                    }
                    for (const QJsonValue& mv : val.value(QStringLiteral("missingDevices")).toArray()) {
                        res.missingDevices.append(mv.toString());
                    }
                    emitProgress(96, AppLang::tr("阶段 5/5：已完成原理图连线、PCB 器件摆放与实时坐标回读，正在切至嘉立创 EDA 窗口...",
                                                 "Stage 5/5: Schematic & PCB placement finished and synced, focusing JLCEDA Pro..."));
                } else {
                    res.error = invRep.error.isEmpty()
                        ? AppLang::tr("嘉立创 EDA 自动化构建原理图/PCB 失败。", "JLCEDA schematic/PCB build failed.")
                        : invRep.error;
                }
            }
        }

        // 无头模式或构建失败时立即销毁/释放会话；keepWindowOpen=true 且成功时保留会话以便实时回读用户调整后的 PCB 坐标
        if (!keepWindowOpen || !res.ok) {
            QStringList closeArgs{QStringLiteral("session"), QStringLiteral("close"), QStringLiteral("--session"), sid};
            if (!keepWindowOpen) {
                closeArgs << QStringLiteral("--destroy") << QStringLiteral("true");
            }
            runCliJsonSync(exePath, closeArgs, 15000);
        }

#ifdef Q_OS_WIN
        if (res.ok && keepWindowOpen) {
            if (HWND hw = findJlcWindowByProjectHint(QString(), res.projectName)) {
                bringWindowToFront(hw);
            }
        }
#endif
        if (res.ok) {
            emitProgress(100, AppLang::tr("已在嘉立创 EDA 专业版中放好真实原理图与驱动 PCB！",
                                          "Real schematic & placed driver PCB are now open in JLCEDA Pro!"));
        }

        if (!guard) return;
        QMetaObject::invokeMethod(guard, [guard, res, onDone = std::move(onDone)]() {
            if (guard && onDone) onDone(res);
        }, Qt::QueuedConnection);
    });
}

void JlcEdaCli::readLivePcbLayoutAsync(const QString& exePath,
                                       const QString& existingSessionId,
                                       const QString& projectNameHint,
                                       double boardHeightMm,
                                       QObject* context,
                                       std::function<void(const DriverEdaResult&)> onDone)
{
    QPointer<QObject> guard(context);
    runInDetachedThread([exePath, existingSessionId, projectNameHint, boardHeightMm, guard, onDone = std::move(onDone)]() mutable {
        DriverEdaResult res;

        auto invokeReadOnSession = [&](const QString& sid, const QString& jsPath) -> CliJsonReply {
            return runCliJsonSync(
                exePath,
                {QStringLiteral("invoke"), QStringLiteral("--session"), sid,
                 QStringLiteral("--timeout"), QStringLiteral("25000"),
                 QStringLiteral("--code-file"), jsPath},
                30000);
        };

        QTemporaryDir tempDir;
        if (!tempDir.isValid()) {
            res.error = AppLang::tr("无法创建临时目录。", "Cannot create temporary directory.");
        } else {
            const QString jsPath = tempDir.filePath(QStringLiteral("read_live_pcb.js"));
            const QString jsCode = QStringLiteral(R"PCBLG_READ(
const MM2MIL = 39.37007874015748;
const bH = %1;
let projInfo = null;
try { projInfo = await eda.dmt_Project.getCurrentProjectInfo(); } catch (e) {}
let comps = [];
try { comps = await eda.pcb_PrimitiveComponent.getAll(); } catch (e) { comps = []; }
if (!comps || comps.length === 0) {
  try {
    const pcbs = await eda.dmt_Pcb.getAllPcbsInfo();
    if (pcbs && pcbs.length > 0 && pcbs[0].uuid) {
      await eda.dmt_EditorControl.openDocument(pcbs[0].uuid);
      await new Promise(r => setTimeout(r, 350));
      comps = await eda.pcb_PrimitiveComponent.getAll();
    }
  } catch (e) {}
}
const livePcbComponents = [];
for (const pc of (comps || [])) {
  try {
    const ref = pc.getState_Designator();
    if (!ref) continue;
    const xMil = Number(pc.getState_X());
    const yMil = Number(pc.getState_Y());
    const layer = Number(pc.getState_Layer());
    const rot = Number(pc.getState_Rotation() || 0);
    livePcbComponents.push({
      refDes: ref,
      xMm: Number((xMil / MM2MIL).toFixed(3)),
      yMm: Number((bH - yMil / MM2MIL).toFixed(3)),
      side: (layer === 1) ? 'Top' : 'Bottom',
      rotationDeg: Number(rot.toFixed(1))
    });
  } catch (e) {}
}
return {
  projectUuid: (projInfo && projInfo.uuid) ? String(projInfo.uuid) : '',
  projectName: (projInfo && (projInfo.friendlyName || projInfo.name)) ? String(projInfo.friendlyName || projInfo.name) : '',
  livePcbComponents
};
)PCBLG_READ").arg(boardHeightMm, 0, 'f', 4);

            QFile f(jsPath);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                res.error = AppLang::tr("无法写入临时回读脚本。", "Cannot write temporary read-back script.");
            } else {
                f.write(jsCode.toUtf8());
                f.close();

                QString activeSid = existingSessionId.trimmed();
                CliJsonReply invRep;
                if (!activeSid.isEmpty()) {
                    invRep = invokeReadOnSession(activeSid, jsPath);
                }

                // 若原会话已失效或未提供，从 session list 查找处于 open 状态的非无头会话
                if (!invRep.ok) {
                    activeSid.clear();
                    const CliJsonReply listRep = runCliJsonSync(exePath, {QStringLiteral("session"), QStringLiteral("list")}, 10000);
                    if (listRep.ok) {
                        const QJsonValue val = listRep.json.value(QStringLiteral("value"));
                        const QJsonArray arr = val.isArray()
                            ? val.toArray()
                            : val.toObject().value(QStringLiteral("sessions")).toArray();
                        QString fallbackSid;
                        for (const QJsonValue& sv : arr) {
                            const QJsonObject so = sv.toObject();
                            const QString st = so.value(QStringLiteral("status")).toString().toLower();
                            const bool headless = so.value(QStringLiteral("headless")).toBool(false);
                            const QString sid = so.value(QStringLiteral("sessionId")).toString().trimmed();
                            const QString title = so.value(QStringLiteral("title")).toString();
                            if (sid.isEmpty() || st != QStringLiteral("open") || headless) continue;
                            if (!projectNameHint.isEmpty() && title.contains(projectNameHint, Qt::CaseInsensitive)) {
                                activeSid = sid;
                                break;
                            }
                            if (fallbackSid.isEmpty()) fallbackSid = sid;
                        }
                        if (activeSid.isEmpty()) activeSid = fallbackSid;
                    }
                    if (!activeSid.isEmpty()) {
                        invRep = invokeReadOnSession(activeSid, jsPath);
                    }
                }

                if (invRep.ok) {
                    const QJsonObject val = invRep.json.value(QStringLiteral("value")).toObject();
                    res.ok = true;
                    res.sessionId = activeSid;
                    res.projectUuid = val.value(QStringLiteral("projectUuid")).toString();
                    res.projectName = val.value(QStringLiteral("projectName")).toString();
                    res.livePcbComponents = val.value(QStringLiteral("livePcbComponents")).toArray();
                    res.pcbMovedCount = res.livePcbComponents.size();
                    if (res.livePcbComponents.isEmpty()) {
                        res.ok = false;
                        res.error = AppLang::tr(
                            "嘉立创 EDA 当前工程的 PCB 中未读取到已放置封装，请先点击步骤 ① 在嘉立创中生成原理图与 PCB。",
                            "No placed PCB components were found in the active JLCEDA project. Please run Step 1 first.");
                    }
                } else {
                    res.error = invRep.error.isEmpty()
                        ? AppLang::tr("未找到活动的嘉立创 EDA 会话，请先点击步骤 ① 在嘉立创中生成并打开驱动 PCB。",
                                      "No active JLCEDA Pro session found. Please click Step 1 to build & open the driver PCB first.")
                        : invRep.error;
                }
            }
        }

        if (!guard) return;
        QMetaObject::invokeMethod(guard, [guard, res, onDone = std::move(onDone)]() {
            if (guard && onDone) onDone(res);
        }, Qt::QueuedConnection);
    });
}

void JlcEdaCli::releaseSessionAsync(const QString& exePath, const QString& sessionId, bool destroyWindow)
{
    if (exePath.isEmpty() || sessionId.isEmpty()) return;
    runInDetachedThread([exePath, sessionId, destroyWindow]() {
        QStringList args{QStringLiteral("session"), QStringLiteral("close"), QStringLiteral("--session"), sessionId};
        if (destroyWindow) {
            args << QStringLiteral("--destroy") << QStringLiteral("true");
        }
        runCliJsonSync(exePath, args, 10000);
    });
}
