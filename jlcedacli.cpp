#include "jlcedacli.h"
#include "applang.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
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
