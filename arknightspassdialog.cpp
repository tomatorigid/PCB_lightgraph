#include "arknightspassdialog.h"
#include "applang.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHash>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtGlobal>

#include <atomic>
#include <functional>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#endif

// ============================================================================
// 1. 本地回环 HTTP 服务：从 Qt 资源离线提供生成器页面，并接收 /api/import 回传
// ============================================================================
class PassAssetServer : public QObject {
    Q_OBJECT
public:
    using ImportCallback = std::function<bool(const ArknightsPassImportPayload&, QString*)>;

    explicit PassAssetServer(ImportCallback cb, QObject* parent = nullptr)
        : QObject(parent), m_importCallback(std::move(cb)) {
        m_server = new QTcpServer(this);
        connect(m_server, &QTcpServer::newConnection, this, &PassAssetServer::onNewConnection);
    }

    bool start() {
        if (m_server->isListening()) return true;
        return m_server->listen(QHostAddress::LocalHost, 0);
    }

    quint16 port() const {
        return m_server ? m_server->serverPort() : 0;
    }

    QString baseUrl() const {
        if (!m_server || !m_server->isListening()) return {};
        return QStringLiteral("http://127.0.0.1:%1/").arg(m_server->serverPort());
    }

private:
    struct PendingRequest {
        QByteArray buffer;
        bool headersParsed = false;
        int headerEnd = -1;
        qint64 contentLength = 0;
        QByteArray method;
        QByteArray target;
        QHash<QByteArray, QByteArray> headers;
    };

    static QByteArray mimeTypeForPath(const QString& path) {
        const QString lower = path.toLower();
        if (lower.endsWith(QStringLiteral(".html")) || lower.endsWith(QStringLiteral(".htm")))
            return "text/html; charset=utf-8";
        if (lower.endsWith(QStringLiteral(".css")))
            return "text/css; charset=utf-8";
        if (lower.endsWith(QStringLiteral(".js")))
            return "application/javascript; charset=utf-8";
        if (lower.endsWith(QStringLiteral(".png")))
            return "image/png";
        if (lower.endsWith(QStringLiteral(".jpg")) || lower.endsWith(QStringLiteral(".jpeg")))
            return "image/jpeg";
        if (lower.endsWith(QStringLiteral(".svg")))
            return "image/svg+xml";
        if (lower.endsWith(QStringLiteral(".json")))
            return "application/json; charset=utf-8";
        return "text/plain; charset=utf-8";
    }

    static bool isLoopbackHostHeader(const QByteArray& host) {
        const QByteArray h = host.trimmed().toLower();
        return h.startsWith("127.0.0.1") || h.startsWith("localhost");
    }

    static void sendResponse(QTcpSocket* sock, int statusCode, const QByteArray& statusText,
                             const QByteArray& contentType, const QByteArray& body) {
        if (!sock || sock->state() != QAbstractSocket::ConnectedState) return;
        QByteArray resp;
        resp.reserve(256 + body.size());
        resp.append("HTTP/1.1 ");
        resp.append(QByteArray::number(statusCode));
        resp.append(' ');
        resp.append(statusText);
        resp.append("\r\nContent-Type: ");
        resp.append(contentType);
        resp.append("\r\nContent-Length: ");
        resp.append(QByteArray::number(body.size()));
        resp.append("\r\nCache-Control: no-store");
        resp.append("\r\nConnection: close\r\n\r\n");
        resp.append(body);
        sock->write(resp);
        sock->flush();
        sock->disconnectFromHost();
    }

    void onNewConnection() {
        while (QTcpSocket* sock = m_server->nextPendingConnection()) {
            m_pending.insert(sock, PendingRequest());
            connect(sock, &QTcpSocket::readyRead, this, [this, sock]() { onReadyRead(sock); });
            connect(sock, &QTcpSocket::disconnected, this, [this, sock]() {
                m_pending.remove(sock);
                sock->deleteLater();
            });
        }
    }

    void onReadyRead(QTcpSocket* sock) {
        auto it = m_pending.find(sock);
        if (it == m_pending.end()) return;
        PendingRequest& req = it.value();
        req.buffer.append(sock->readAll());

        // 限制最大请求体 36 MiB（足够容纳 3x 900DPI PNG base64）
        static constexpr qint64 kMaxPayloadBytes = 36LL * 1024 * 1024;
        if (req.buffer.size() > kMaxPayloadBytes) {
            sendResponse(sock, 413, "Payload Too Large", "application/json; charset=utf-8",
                         "{\"ok\":false,\"error\":\"Payload too large\"}");
            m_pending.remove(sock);
            return;
        }

        if (!req.headersParsed) {
            const int sep = req.buffer.indexOf("\r\n\r\n");
            if (sep < 0) return;
            req.headerEnd = sep + 4;
            req.headersParsed = true;

            const QByteArray head = req.buffer.left(sep);
            const QList<QByteArray> lines = head.split('\n');
            if (lines.isEmpty()) {
                sendResponse(sock, 400, "Bad Request", "text/plain; charset=utf-8", "Bad Request");
                m_pending.remove(sock);
                return;
            }
            const QList<QByteArray> parts = lines.first().trimmed().split(' ');
            if (parts.size() < 2) {
                sendResponse(sock, 400, "Bad Request", "text/plain; charset=utf-8", "Bad Request");
                m_pending.remove(sock);
                return;
            }
            req.method = parts[0].toUpper();
            req.target = parts[1];
            for (int i = 1; i < lines.size(); ++i) {
                const QByteArray line = lines[i].trimmed();
                const int colon = line.indexOf(':');
                if (colon <= 0) continue;
                const QByteArray key = line.left(colon).trimmed().toLower();
                const QByteArray val = line.mid(colon + 1).trimmed();
                req.headers.insert(key, val);
            }
            req.contentLength = req.headers.value("content-length").toLongLong();
            if (req.contentLength < 0 || req.contentLength > kMaxPayloadBytes) {
                sendResponse(sock, 413, "Payload Too Large", "application/json; charset=utf-8",
                             "{\"ok\":false,\"error\":\"Invalid content length\"}");
                m_pending.remove(sock);
                return;
            }
        }

        const qint64 bodyReceived = req.buffer.size() - req.headerEnd;
        if (bodyReceived < req.contentLength) return;

        const QByteArray body = req.buffer.mid(req.headerEnd, int(req.contentLength));
        const QByteArray method = req.method;
        const QByteArray target = req.target;
        const QHash<QByteArray, QByteArray> headers = req.headers;
        m_pending.remove(sock);

        handleHttpRequest(sock, method, target, headers, body);
    }

    void handleHttpRequest(QTcpSocket* sock, const QByteArray& method, const QByteArray& target,
                           const QHash<QByteArray, QByteArray>& headers, const QByteArray& body) {
        if (!isLoopbackHostHeader(headers.value("host"))) {
            sendResponse(sock, 403, "Forbidden", "text/plain; charset=utf-8", "Forbidden");
            return;
        }
        const QByteArray origin = headers.value("origin");
        if (!origin.isEmpty() && !origin.startsWith("http://127.0.0.1:") && !origin.startsWith("http://localhost:")) {
            sendResponse(sock, 403, "Forbidden", "text/plain; charset=utf-8", "Forbidden Origin");
            return;
        }

        const int qpos = target.indexOf('?');
        QString path = QUrl::fromPercentEncoding(qpos >= 0 ? target.left(qpos) : target);
        if (path.isEmpty() || path == QStringLiteral("/")) {
            path = QStringLiteral("/index.html");
        }

        if (method == "GET" && path == QStringLiteral("/api/info")) {
            QJsonObject info;
            info.insert(QStringLiteral("host"), QStringLiteral("PCB_lightgraph"));
            info.insert(QStringLiteral("lang"), AppLang::isEnglish() ? QStringLiteral("en") : QStringLiteral("zh"));
            sendResponse(sock, 200, "OK", "application/json; charset=utf-8",
                         QJsonDocument(info).toJson(QJsonDocument::Compact));
            return;
        }

        if (method == "POST" && path == QStringLiteral("/api/import")) {
            handleImportPost(sock, body);
            return;
        }

        if (method != "GET") {
            sendResponse(sock, 405, "Method Not Allowed", "text/plain; charset=utf-8", "Method Not Allowed");
            return;
        }

        // 防止路径穿越
        const QString cleanRel = QDir::cleanPath(path.mid(1));
        if (cleanRel.startsWith(QStringLiteral("..")) || cleanRel.contains(QStringLiteral("/../"))) {
            sendResponse(sock, 403, "Forbidden", "text/plain; charset=utf-8", "Forbidden");
            return;
        }

        const QString resPath = QStringLiteral(":/arknights-pass-generator/") + cleanRel;
        QFile f(resPath);
        if (!f.exists() || !f.open(QIODevice::ReadOnly)) {
            sendResponse(sock, 404, "Not Found", "text/plain; charset=utf-8", "Not Found");
            return;
        }
        const QByteArray data = f.readAll();
        sendResponse(sock, 200, "OK", mimeTypeForPath(cleanRel), data);
    }

    void handleImportPost(QTcpSocket* sock, const QByteArray& body) {
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(body, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) {
            sendResponse(sock, 400, "Bad Request", "application/json; charset=utf-8",
                         "{\"ok\":false,\"error\":\"Invalid JSON\"}");
            return;
        }

        const QJsonObject obj = doc.object();
        QString b64 = obj.value(QStringLiteral("imageBase64")).toString();
        const int comma = b64.indexOf(QLatin1Char(','));
        if (comma >= 0 && b64.left(comma).contains(QStringLiteral("base64"))) {
            b64 = b64.mid(comma + 1);
        }
        const QByteArray pngBytes = QByteArray::fromBase64(b64.toLatin1());
        QImage img;
        if (pngBytes.isEmpty() || !img.loadFromData(pngBytes, "PNG")) {
            sendResponse(sock, 400, "Bad Request", "application/json; charset=utf-8",
                         "{\"ok\":false,\"error\":\"Invalid PNG data\"}");
            return;
        }

        ArknightsPassImportPayload payload;
        payload.image = img;
        payload.embossTextAndPattern = obj.value(QStringLiteral("embossTextAndPattern")).toBool(true);
        QString reliefB64 = obj.value(QStringLiteral("reliefMaskBase64")).toString();
        if (!reliefB64.isEmpty()) {
            const int rComma = reliefB64.indexOf(QLatin1Char(','));
            if (rComma >= 0 && reliefB64.left(rComma).contains(QStringLiteral("base64"))) {
                reliefB64 = reliefB64.mid(rComma + 1);
            }
            const QByteArray reliefBytes = QByteArray::fromBase64(reliefB64.toLatin1());
            QImage rImg;
            if (!reliefBytes.isEmpty() && rImg.loadFromData(reliefBytes, "PNG")) {
                payload.reliefMask = rImg;
            }
        }
        const int rawSide = obj.value(QStringLiteral("targetSide")).toInt(2);
        payload.targetSide = (rawSide == 0 || rawSide == 1 || rawSide == 2) ? rawSide : 2;
        payload.isColorSilk = obj.value(QStringLiteral("isColorSilk")).toBool(true);
        payload.syncBoardShape = obj.value(QStringLiteral("syncBoardShape")).toBool(true);
        payload.cardType = obj.value(QStringLiteral("cardType")).toString(QStringLiteral("pass"));
        payload.orientation = obj.value(QStringLiteral("orientation")).toString(QStringLiteral("vertical"));
        payload.title = obj.value(QStringLiteral("title")).toString();
        payload.widthMm = obj.value(QStringLiteral("widthMm")).toDouble(50.0);
        payload.heightMm = obj.value(QStringLiteral("heightMm")).toDouble(100.0);
        payload.cornerRadiusPct = obj.value(QStringLiteral("cornerRadiusPct")).toInt(0);
        payload.holeEnabled = obj.value(QStringLiteral("holeEnabled")).toBool(false);
        payload.holeShape = obj.value(QStringLiteral("holeShape")).toInt(BoardShapeConfig::Slot);
        payload.holePreset = obj.value(QStringLiteral("holePreset")).toInt(BoardShapeConfig::Custom);
        payload.holePosXPct = obj.value(QStringLiteral("holePosXPct")).toInt(50);
        payload.holePosYPct = obj.value(QStringLiteral("holePosYPct")).toInt(4);
        payload.holeDiameterPct = obj.value(QStringLiteral("holeDiameterPct")).toInt(6);
        payload.holeSlotLengthPct = obj.value(QStringLiteral("holeSlotLengthPct")).toInt(45);

        const QJsonArray outlineArr = obj.value(QStringLiteral("customOutlineNorm")).toArray();
        payload.customOutlineNorm.reserve(outlineArr.size());
        for (const QJsonValue& v : outlineArr) {
            const QJsonArray pt = v.toArray();
            if (pt.size() == 2) {
                payload.customOutlineNorm.append(QPointF(pt[0].toDouble(), pt[1].toDouble()));
            }
        }

        const QJsonArray regionsArr = obj.value(QStringLiteral("regions")).toArray();
        payload.regions.reserve(regionsArr.size());
        for (const QJsonValue& rv : regionsArr) {
            const QJsonObject robj = rv.toObject();
            ArknightsPassRegionSpec spec;
            spec.name = robj.value(QStringLiteral("name")).toString().trimmed();
            const QJsonArray polysArr = robj.value(QStringLiteral("polygons")).toArray();
            for (const QJsonValue& pv : polysArr) {
                const QJsonArray polyJson = pv.toArray();
                QVector<QPointF> poly;
                poly.reserve(polyJson.size());
                for (const QJsonValue& ptv : polyJson) {
                    const QJsonArray pt = ptv.toArray();
                    if (pt.size() == 2) poly.append(QPointF(pt[0].toDouble(), pt[1].toDouble()));
                }
                if (poly.size() >= 3) spec.polygonsNorm.append(poly);
            }
            if (!spec.name.isEmpty() && !spec.polygonsNorm.isEmpty()) {
                payload.regions.append(spec);
            }
        }

        QString importErr;
        const bool ok = m_importCallback ? m_importCallback(payload, &importErr) : false;
        QJsonObject respObj;
        respObj.insert(QStringLiteral("ok"), ok);
        if (!ok) {
            respObj.insert(QStringLiteral("error"), importErr.isEmpty() ? QStringLiteral("Import failed") : importErr);
        }
        sendResponse(sock, ok ? 200 : 500, ok ? "OK" : "Internal Server Error",
                     "application/json; charset=utf-8",
                     QJsonDocument(respObj).toJson(QJsonDocument::Compact));
    }

    QTcpServer* m_server = nullptr;
    QHash<QTcpSocket*, PendingRequest> m_pending;
    ImportCallback m_importCallback;
};

// ============================================================================
// 2. 轻量级 Windows Edge WebView2 宿主控件（零静态 SDK 依赖，动态加载 WebView2Loader.dll）
// ============================================================================
#ifdef Q_OS_WIN
namespace WebView2Abi {

struct ICoreWebView2;
struct ICoreWebView2Controller;
struct ICoreWebView2Environment;
struct ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler;
struct ICoreWebView2CreateCoreWebView2ControllerCompletedHandler;

using PfnCreateCoreWebView2EnvironmentWithOptions = HRESULT(STDAPICALLTYPE*)(
    PCWSTR browserExecutableFolder,
    PCWSTR userDataFolder,
    void* environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* environmentCreatedHandler);

// 与微软官方 WebView2.h 冻结 ABI 严格一致的最小 COM 虚表调用封装
static inline HRESULT envCreateController(
    ICoreWebView2Environment* env,
    HWND parentWindow,
    ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* handler) {
    using Fn = HRESULT(STDMETHODCALLTYPE*)(void*, HWND, void*);
    auto** vtbl = *reinterpret_cast<void***>(env);
    return reinterpret_cast<Fn>(vtbl[3])(env, parentWindow, handler);
}

static inline HRESULT controllerPutIsVisible(ICoreWebView2Controller* ctrl, BOOL visible) {
    using Fn = HRESULT(STDMETHODCALLTYPE*)(void*, BOOL);
    auto** vtbl = *reinterpret_cast<void***>(ctrl);
    return reinterpret_cast<Fn>(vtbl[4])(ctrl, visible);
}

static inline HRESULT controllerPutBounds(ICoreWebView2Controller* ctrl, RECT bounds) {
    using Fn = HRESULT(STDMETHODCALLTYPE*)(void*, RECT);
    auto** vtbl = *reinterpret_cast<void***>(ctrl);
    return reinterpret_cast<Fn>(vtbl[6])(ctrl, bounds);
}

static inline HRESULT controllerClose(ICoreWebView2Controller* ctrl) {
    using Fn = HRESULT(STDMETHODCALLTYPE*)(void*);
    auto** vtbl = *reinterpret_cast<void***>(ctrl);
    return reinterpret_cast<Fn>(vtbl[24])(ctrl);
}

static inline HRESULT controllerGetCoreWebView2(ICoreWebView2Controller* ctrl, ICoreWebView2** outWebView) {
    using Fn = HRESULT(STDMETHODCALLTYPE*)(void*, ICoreWebView2**);
    auto** vtbl = *reinterpret_cast<void***>(ctrl);
    return reinterpret_cast<Fn>(vtbl[25])(ctrl, outWebView);
}

static inline HRESULT webViewNavigate(ICoreWebView2* wv, LPCWSTR uri) {
    using Fn = HRESULT(STDMETHODCALLTYPE*)(void*, LPCWSTR);
    auto** vtbl = *reinterpret_cast<void***>(wv);
    return reinterpret_cast<Fn>(vtbl[5])(wv, uri);
}

template <typename ArgT>
class CompletedHandler final : public IUnknown {
public:
    using Callback = std::function<void(HRESULT, ArgT*)>;

    explicit CompletedHandler(Callback cb) : m_cb(std::move(cb)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (riid == IID_IUnknown) {
            *ppvObject = static_cast<IUnknown*>(this);
            AddRef();
            return S_OK;
        }
        // WebView2 内部可能查询特定完成回调 IID，返回 this 以保持兼容
        *ppvObject = static_cast<IUnknown*>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(++m_refCount);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = static_cast<ULONG>(--m_refCount);
        if (n == 0) delete this;
        return n;
    }

    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, ArgT* arg) {
        if (m_cb) m_cb(errorCode, arg);
        return S_OK;
    }

private:
    std::atomic<LONG> m_refCount{1};
    Callback m_cb;
};

static HMODULE loadWebView2LoaderDll() {
    static HMODULE cached = nullptr;
    if (cached) return cached;

    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(appDir).filePath(QStringLiteral("WebView2Loader.dll")),
        QDir(appDir).filePath(QStringLiteral("third_party/webview2/x64/WebView2Loader.dll")),
        QDir(appDir).filePath(QStringLiteral("../third_party/webview2/x64/WebView2Loader.dll")),
        QDir(appDir).filePath(QStringLiteral("../../PCB_lightgraph/third_party/webview2/x64/WebView2Loader.dll")),
        QStringLiteral("WebView2Loader.dll")
    };
    for (const QString& p : candidates) {
        if (p != QStringLiteral("WebView2Loader.dll") && !QFileInfo::exists(p)) continue;
        const std::wstring wpath = QDir::toNativeSeparators(p).toStdWString();
        HMODULE h = LoadLibraryW(wpath.c_str());
        if (h) {
            cached = h;
            return cached;
        }
    }
    return nullptr;
}

} // namespace WebView2Abi
#endif

class WebView2HostWidget : public QWidget {
    Q_OBJECT
public:
    explicit WebView2HostWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setAttribute(Qt::WA_NativeWindow, true);
        setMinimumSize(640, 480);

        m_fallbackBox = new QWidget(this);
        QVBoxLayout* fl = new QVBoxLayout(m_fallbackBox);
        fl->setAlignment(Qt::AlignCenter);
        fl->setSpacing(12);

        m_fallbackTitle = new QLabel(m_fallbackBox);
        m_fallbackTitle->setAlignment(Qt::AlignCenter);
        m_fallbackTitle->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 700;"));

        m_fallbackDetail = new QLabel(m_fallbackBox);
        m_fallbackDetail->setAlignment(Qt::AlignCenter);
        m_fallbackDetail->setWordWrap(true);
        m_fallbackDetail->setStyleSheet(QStringLiteral("color: #9aa4b2; font-size: 12px;"));

        m_fallbackBtn = new QPushButton(m_fallbackBox);
        m_fallbackBtn->setFixedWidth(220);
        connect(m_fallbackBtn, &QPushButton::clicked, this, [this]() {
            if (!m_url.isEmpty()) QDesktopServices::openUrl(QUrl(m_url));
        });

        fl->addWidget(m_fallbackTitle);
        fl->addWidget(m_fallbackDetail);
        fl->addWidget(m_fallbackBtn, 0, Qt::AlignHCenter);

        QVBoxLayout* root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->addWidget(m_fallbackBox);
        m_fallbackBox->hide();
    }

    ~WebView2HostWidget() override {
        shutdownWebView();
    }

    void loadUrl(const QString& url) {
        m_url = url;
#ifdef Q_OS_WIN
        if (m_webView) {
            const std::wstring wurl = m_url.toStdWString();
            WebView2Abi::webViewNavigate(m_webView, wurl.c_str());
            return;
        }
        if (!m_initStarted) {
            m_initStarted = true;
            // 延迟一帧确保原生 HWND 尺寸已经布局完成
            QTimer::singleShot(0, this, &WebView2HostWidget::initWebView2);
        }
#else
        showFallback(AppLang::tr("当前平台暂不支持内嵌 WebView2", "Embedded WebView2 is only available on Windows"),
                     AppLang::tr("已启动本地离线服务，可点击下方按钮在系统浏览器中使用并一键回传到 PCB_lightgraph。",
                                 "Local offline server is running. Click below to open in your system browser."));
#endif
    }

    void reload() {
        if (!m_url.isEmpty()) loadUrl(m_url);
    }

    void shutdownWebView() {
#ifdef Q_OS_WIN
        m_alive = false;
        if (m_webView) {
            reinterpret_cast<IUnknown*>(m_webView)->Release();
            m_webView = nullptr;
        }
        if (m_controller) {
            WebView2Abi::controllerClose(m_controller);
            reinterpret_cast<IUnknown*>(m_controller)->Release();
            m_controller = nullptr;
        }
        if (m_env) {
            reinterpret_cast<IUnknown*>(m_env)->Release();
            m_env = nullptr;
        }
#endif
    }

    void retranslateFallback() {
        if (!m_fallbackBox->isVisible()) return;
        m_fallbackBtn->setText(AppLang::tr("在系统浏览器中打开", "Open in System Browser"));
    }

signals:
    void statusChanged(const QString& text);

protected:
    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        updateWebViewBounds();
    }

private:
    void showFallback(const QString& title, const QString& detail) {
        m_fallbackTitle->setText(title);
        m_fallbackDetail->setText(detail);
        m_fallbackBtn->setText(AppLang::tr("在系统浏览器中打开", "Open in System Browser"));
        m_fallbackBox->show();
        emit statusChanged(title);
    }

    void updateWebViewBounds() {
#ifdef Q_OS_WIN
        if (!m_controller) return;
        HWND hwnd = reinterpret_cast<HWND>(winId());
        RECT rc{};
        if (!GetClientRect(hwnd, &rc)) {
            const qreal dpr = devicePixelRatioF();
            rc.left = 0;
            rc.top = 0;
            rc.right = qRound(width() * dpr);
            rc.bottom = qRound(height() * dpr);
        }
        WebView2Abi::controllerPutBounds(m_controller, rc);
#endif
    }

#ifdef Q_OS_WIN
    void initWebView2() {
        HMODULE dll = WebView2Abi::loadWebView2LoaderDll();
        if (!dll) {
            showFallback(
                AppLang::tr("未找到 WebView2Loader.dll，已切换为浏览器模式",
                            "WebView2Loader.dll not found — browser mode active"),
                AppLang::tr("请点击下方按钮在系统浏览器中打开本地离线生成器，点击「一键导入到 PCB_lightgraph」仍可直接回传主程序。",
                            "Click below to open the offline generator in your system browser. One-click import still works."));
            return;
        }

        auto createEnv = reinterpret_cast<WebView2Abi::PfnCreateCoreWebView2EnvironmentWithOptions>(
            GetProcAddress(dll, "CreateCoreWebView2EnvironmentWithOptions"));
        if (!createEnv) {
            showFallback(
                AppLang::tr("WebView2Loader.dll 版本不兼容", "Incompatible WebView2Loader.dll"),
                AppLang::tr("请点击下方按钮在系统浏览器中使用本地离线生成器。",
                            "Click below to use the offline generator in your system browser."));
            return;
        }

        const QString userDataRoot = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        const QString userDataDir = QDir(userDataRoot).filePath(QStringLiteral("webview2_pass"));
        QDir().mkpath(userDataDir);
        const std::wstring wUserData = QDir::toNativeSeparators(userDataDir).toStdWString();

        emit statusChanged(AppLang::tr("正在初始化内嵌 WebView2...", "Initializing embedded WebView2..."));

        QPointer<WebView2HostWidget> guard(this);
        auto* envHandler = new WebView2Abi::CompletedHandler<WebView2Abi::ICoreWebView2Environment>(
            [guard](HRESULT hr, WebView2Abi::ICoreWebView2Environment* env) {
                if (!guard || !guard->m_alive) return;
                if (FAILED(hr) || !env) {
                    guard->showFallback(
                        AppLang::tr("系统未安装 Edge WebView2 运行时，已切换为浏览器模式",
                                    "Edge WebView2 Runtime not installed — browser mode active"),
                        AppLang::tr("可点击下方按钮在系统浏览器中打开本地离线生成器，同样支持一键导入到 PCB_lightgraph。",
                                    "Click below to open the offline generator in your browser; one-click import works seamlessly."));
                    return;
                }
                guard->m_env = env;
                reinterpret_cast<IUnknown*>(guard->m_env)->AddRef();

                auto* ctrlHandler = new WebView2Abi::CompletedHandler<WebView2Abi::ICoreWebView2Controller>(
                    [guard](HRESULT chr, WebView2Abi::ICoreWebView2Controller* ctrl) {
                        if (!guard || !guard->m_alive) return;
                        if (FAILED(chr) || !ctrl) {
                            guard->showFallback(
                                AppLang::tr("WebView2 控制器创建失败", "Failed to create WebView2 controller"),
                                AppLang::tr("可点击下方按钮在系统浏览器中使用本地离线生成器。",
                                            "Click below to open the offline generator in your browser."));
                            return;
                        }
                        guard->m_controller = ctrl;
                        reinterpret_cast<IUnknown*>(guard->m_controller)->AddRef();
                        WebView2Abi::controllerPutIsVisible(guard->m_controller, TRUE);
                        guard->updateWebViewBounds();

                        WebView2Abi::ICoreWebView2* wv = nullptr;
                        if (SUCCEEDED(WebView2Abi::controllerGetCoreWebView2(guard->m_controller, &wv)) && wv) {
                            guard->m_webView = wv;
                            guard->m_fallbackBox->hide();
                            if (!guard->m_url.isEmpty()) {
                                const std::wstring wurl = guard->m_url.toStdWString();
                                WebView2Abi::webViewNavigate(guard->m_webView, wurl.c_str());
                            }
                            emit guard->statusChanged(AppLang::tr("离线就绪（内嵌 WebView2）", "Offline Ready (Embedded WebView2)"));
                        }
                    });

                HWND hwnd = reinterpret_cast<HWND>(guard->winId());
                const HRESULT chr = WebView2Abi::envCreateController(
                    guard->m_env, hwnd,
                    reinterpret_cast<WebView2Abi::ICoreWebView2CreateCoreWebView2ControllerCompletedHandler*>(ctrlHandler));
                ctrlHandler->Release();
                if (FAILED(chr)) {
                    guard->showFallback(
                        AppLang::tr("WebView2 挂载窗口失败", "Failed to attach WebView2"),
                        AppLang::tr("请点击下方按钮在系统浏览器中使用本地离线生成器。",
                                    "Click below to open the offline generator in your browser."));
                }
            });

        const HRESULT hr = createEnv(
            nullptr,
            wUserData.c_str(),
            nullptr,
            reinterpret_cast<WebView2Abi::ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*>(envHandler));
        envHandler->Release();
        if (FAILED(hr)) {
            showFallback(
                AppLang::tr("无法启动 WebView2 运行时，已切换为浏览器模式",
                            "Unable to start WebView2 Runtime — browser mode active"),
                AppLang::tr("请点击下方按钮在系统浏览器中打开本地离线生成器，同样支持一键导入到 PCB_lightgraph。",
                            "Click below to open the offline generator in your browser; one-click import works seamlessly."));
        }
    }

    bool m_alive = true;
    bool m_initStarted = false;
    WebView2Abi::ICoreWebView2Environment* m_env = nullptr;
    WebView2Abi::ICoreWebView2Controller* m_controller = nullptr;
    WebView2Abi::ICoreWebView2* m_webView = nullptr;
#endif

    QString m_url;
    QWidget* m_fallbackBox = nullptr;
    QLabel* m_fallbackTitle = nullptr;
    QLabel* m_fallbackDetail = nullptr;
    QPushButton* m_fallbackBtn = nullptr;
};

// ============================================================================
// 3. ArknightsPassDialog 主窗口
// ============================================================================
ArknightsPassDialog::ArknightsPassDialog(QWidget* parent)
    : QDialog(parent, Qt::Window | Qt::WindowMinimizeButtonHint | Qt::WindowMaximizeButtonHint | Qt::WindowCloseButtonHint) {
    resize(1340, 860);
    setMinimumSize(960, 640);

    m_server = new PassAssetServer(
        [this](const ArknightsPassImportPayload& payload, QString* outError) -> bool {
            QString err;
            emit importRequested(payload, &err);
            if (!err.isEmpty()) {
                if (outError) *outError = err;
                return false;
            }
            return true;
        },
        this);

    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    QWidget* bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("arknightsPassToolbar"));
    QHBoxLayout* barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(10, 6, 10, 6);
    barLayout->setSpacing(8);

    m_statusLabel = new QLabel(bar);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #9aa4b2; font-size: 12px;"));

    m_btnReload = new QPushButton(bar);
    connect(m_btnReload, &QPushButton::clicked, this, &ArknightsPassDialog::reloadPage);

    m_btnOpenBrowser = new QPushButton(bar);
    connect(m_btnOpenBrowser, &QPushButton::clicked, this, &ArknightsPassDialog::openInSystemBrowser);

    barLayout->addWidget(m_statusLabel, 1);
    barLayout->addWidget(m_btnReload);
    barLayout->addWidget(m_btnOpenBrowser);

    m_webHost = new WebView2HostWidget(this);
    connect(m_webHost, &WebView2HostWidget::statusChanged, this, [this](const QString& text) {
        if (m_statusLabel) m_statusLabel->setText(text);
    });

    root->addWidget(bar);
    root->addWidget(m_webHost, 1);

    retranslateUi();

    if (m_server->start()) {
        m_webHost->loadUrl(m_server->baseUrl());
    } else {
        m_statusLabel->setText(AppLang::tr("本地回环服务启动失败", "Failed to start local loopback server"));
    }
}

ArknightsPassDialog::~ArknightsPassDialog() {
    if (m_webHost) m_webHost->shutdownWebView();
}

void ArknightsPassDialog::retranslateUi() {
    setWindowTitle(AppLang::tr("明日方舟通行证生成器 (HKR Studio) — PCB_lightgraph",
                               "Arknights Pass Generator (HKR Studio) — PCB_lightgraph"));
    if (m_btnReload) m_btnReload->setText(AppLang::tr("重新加载", "Reload"));
    if (m_btnOpenBrowser) m_btnOpenBrowser->setText(AppLang::tr("在浏览器中打开", "Open in Browser"));
    if (m_webHost) m_webHost->retranslateFallback();
}

QString ArknightsPassDialog::serverUrl() const {
    return m_server ? m_server->baseUrl() : QString();
}

void ArknightsPassDialog::openInSystemBrowser() {
    const QString url = serverUrl();
    if (!url.isEmpty()) QDesktopServices::openUrl(QUrl(url));
}

void ArknightsPassDialog::reloadPage() {
    if (m_webHost) m_webHost->reload();
}

void ArknightsPassDialog::closeEvent(QCloseEvent* event) {
    // 隐藏而非销毁，保留用户当前编辑状态，下次秒开
    hide();
    event->ignore();
}

#include "arknightspassdialog.moc"
