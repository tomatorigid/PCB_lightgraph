#include "mcpserver.h"
#include "appinfo.h"

#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <cmath>

namespace {
const int MaxRequestBytes = 8 * 1024 * 1024;
const int MaxHeaderBytes = 64 * 1024;
const int MaxLineBytes = 16 * 1024;

QJsonObject schemaProperty(const QString &type, const QString &description)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), type);
    o.insert(QStringLiteral("description"), description);
    return o;
}

QJsonObject tool(const QString &name, const QString &description, const QJsonObject &properties,
                 const QJsonArray &required = QJsonArray())
{
    QJsonObject input;
    input.insert(QStringLiteral("type"), QStringLiteral("object"));
    input.insert(QStringLiteral("properties"), properties);
    if (!required.isEmpty())
        input.insert(QStringLiteral("required"), required);
    QJsonObject result;
    result.insert(QStringLiteral("name"), name);
    result.insert(QStringLiteral("description"), description);
    result.insert(QStringLiteral("inputSchema"), input);
    return result;
}

QJsonObject enumProperty(const QString &description, const QJsonArray &values)
{
    QJsonObject o = schemaProperty(QStringLiteral("string"), description);
    o.insert(QStringLiteral("enum"), values);
    return o;
}
}

McpServer::McpServer(QObject *parent)
    : QObject(parent), m_server(new QTcpServer(this))
{
    connect(m_server, &QTcpServer::newConnection, this, &McpServer::onConnection);
}

bool McpServer::start(quint16 port, Handler handler)
{
    m_handler = std::move(handler);
    if (m_server->isListening())
        m_server->close();
    m_lastError.clear();
    if (port == 0) {
        m_lastError = QStringLiteral("端口无效");
        return false;
    }
    const bool listening = m_server->listen(QHostAddress::LocalHost, port);
    if (listening) {
        m_port = m_server->serverPort();
    } else {
        m_port = 0;
        m_lastError = m_server->errorString();
    }
    return listening;
}

void McpServer::stop()
{
    if (m_server->isListening())
        m_server->close();
    const QList<QTcpSocket*> sockets = m_buffers.keys();
    for (QTcpSocket* socket : sockets) {
        m_readyReadConnections.take(socket);
        socket->disconnectFromHost();
        socket->deleteLater();
    }
    m_buffers.clear();
    m_processing.clear();
    m_readyReadConnections.clear();
    m_port = 0;
}

bool McpServer::isListening() const
{
    return m_server && m_server->isListening();
}

quint16 McpServer::port() const
{
    return m_server && m_server->isListening() ? m_server->serverPort() : m_port;
}

int McpServer::connectionCount() const
{
    return m_buffers.size();
}

QJsonArray McpServer::tools()
{
    QJsonArray result;
    {
        QJsonObject p;
        QJsonObject includeHidden = schemaProperty(QStringLiteral("boolean"), QStringLiteral("是否包含隐藏控件"));
        includeHidden.insert(QStringLiteral("default"), true);
        p.insert(QStringLiteral("includeHidden"), includeHidden);
        result.append(tool(QStringLiteral("ui_list"), QStringLiteral("列出界面控件"), p));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("id"), schemaProperty(QStringLiteral("string"), QStringLiteral("控件 ID")));
        result.append(tool(QStringLiteral("ui_get"), QStringLiteral("读取控件状态"), p, QJsonArray{QStringLiteral("id")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("id"), schemaProperty(QStringLiteral("string"), QStringLiteral("控件 ID")));
        p.insert(QStringLiteral("action"), enumProperty(QStringLiteral("控件操作"), QJsonArray{QStringLiteral("click"), QStringLiteral("set"), QStringLiteral("expand"), QStringLiteral("collapse"), QStringLiteral("select"), QStringLiteral("open"), QStringLiteral("close")}));
        p.insert(QStringLiteral("value"), schemaProperty(QStringLiteral("any"), QStringLiteral("set/select 操作的值")));
        QJsonObject duration = schemaProperty(QStringLiteral("integer"), QStringLiteral("动画时长毫秒"));
        duration.insert(QStringLiteral("default"), 240);
        p.insert(QStringLiteral("durationMs"), duration);
        result.append(tool(QStringLiteral("ui_act"), QStringLiteral("操作界面控件"), p, QJsonArray{QStringLiteral("id"), QStringLiteral("action")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("view"), enumProperty(QStringLiteral("预览视图"), QJsonArray{QStringLiteral("composite"), QStringLiteral("3d"), QStringLiteral("Top_Copper"), QStringLiteral("Top_Mask"), QStringLiteral("Top_Silk"), QStringLiteral("Bottom_Copper"), QStringLiteral("Bottom_Mask"), QStringLiteral("Bottom_Silk")}));
        result.append(tool(QStringLiteral("preview_state"), QStringLiteral("读取预览状态"), p, QJsonArray{QStringLiteral("view")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("view"), schemaProperty(QStringLiteral("string"), QStringLiteral("预览视图")));
        p.insert(QStringLiteral("zoom"), schemaProperty(QStringLiteral("number"), QStringLiteral("缩放值")));
        p.insert(QStringLiteral("centerX"), schemaProperty(QStringLiteral("number"), QStringLiteral("原图中心 X")));
        p.insert(QStringLiteral("centerY"), schemaProperty(QStringLiteral("number"), QStringLiteral("原图中心 Y")));
        p.insert(QStringLiteral("anchorX"), schemaProperty(QStringLiteral("number"), QStringLiteral("逻辑预览锚点 X")));
        p.insert(QStringLiteral("anchorY"), schemaProperty(QStringLiteral("number"), QStringLiteral("逻辑预览锚点 Y")));
        p.insert(QStringLiteral("durationMs"), schemaProperty(QStringLiteral("integer"), QStringLiteral("动画时长毫秒")));
        result.append(tool(QStringLiteral("preview_zoom"), QStringLiteral("设置预览缩放"), p, QJsonArray{QStringLiteral("view"), QStringLiteral("zoom")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("view"), schemaProperty(QStringLiteral("string"), QStringLiteral("预览视图（composite/3d/Top_Copper/...）")));
        QJsonObject maxWidth = schemaProperty(QStringLiteral("integer"), QStringLiteral("最大宽度"));
        maxWidth.insert(QStringLiteral("default"), 1600);
        p.insert(QStringLiteral("maxWidth"), maxWidth);
        p.insert(QStringLiteral("path"), schemaProperty(QStringLiteral("string"), QStringLiteral("可选输出路径")));
        p.insert(QStringLiteral("yaw"), schemaProperty(QStringLiteral("number"), QStringLiteral("3D 视角偏航角（度）")));
        p.insert(QStringLiteral("pitch"), schemaProperty(QStringLiteral("number"), QStringLiteral("3D 视角俯仰角（度）")));
        p.insert(QStringLiteral("distance"), schemaProperty(QStringLiteral("number"), QStringLiteral("3D 相机距离")));
        result.append(tool(QStringLiteral("preview_screenshot"), QStringLiteral("保存预览截图"), p, QJsonArray{QStringLiteral("view")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("view"), schemaProperty(QStringLiteral("string"), QStringLiteral("预览视图")));
        p.insert(QStringLiteral("phase"), enumProperty(QStringLiteral("指针阶段"), QJsonArray{QStringLiteral("press"), QStringLiteral("move"), QStringLiteral("release"), QStringLiteral("click")}));
        p.insert(QStringLiteral("x"), schemaProperty(QStringLiteral("number"), QStringLiteral("预览逻辑坐标 X")));
        p.insert(QStringLiteral("y"), schemaProperty(QStringLiteral("number"), QStringLiteral("预览逻辑坐标 Y")));
        p.insert(QStringLiteral("button"), enumProperty(QStringLiteral("鼠标按键"), QJsonArray{QStringLiteral("left"), QStringLiteral("middle"), QStringLiteral("right")}));
        p.insert(QStringLiteral("modifiers"), schemaProperty(QStringLiteral("array"), QStringLiteral("shift/ctrl/alt 修饰键")));
        result.append(tool(QStringLiteral("preview_pointer"), QStringLiteral("发送预览指针事件"), p, QJsonArray{QStringLiteral("view"), QStringLiteral("phase"), QStringLiteral("x"), QStringLiteral("y")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("path"), schemaProperty(QStringLiteral("string"), QStringLiteral("正面图片或 .pcblg 工程路径")));
        p.insert(QStringLiteral("backPath"), schemaProperty(QStringLiteral("string"), QStringLiteral("可选：双面艺术画背面图片路径")));
        p.insert(QStringLiteral("artMode"), enumProperty(QStringLiteral("可选：艺术画类型"), QJsonArray{QStringLiteral("backlit"), QStringLiteral("double_sided")}));
        p.insert(QStringLiteral("silkMode"), enumProperty(QStringLiteral("可选：丝印类型"), QJsonArray{QStringLiteral("normal"), QStringLiteral("color")}));
        result.append(tool(QStringLiteral("project_open"), QStringLiteral("打开图片或工程"), p, QJsonArray{QStringLiteral("path")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("path"), schemaProperty(QStringLiteral("string"), QStringLiteral("工程路径")));
        result.append(tool(QStringLiteral("project_save"), QStringLiteral("保存工程"), p, QJsonArray{QStringLiteral("path")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("directory"), schemaProperty(QStringLiteral("string"), QStringLiteral("导出目录")));
        result.append(tool(QStringLiteral("layers_export"), QStringLiteral("导出图层"), p, QJsonArray{QStringLiteral("directory")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("directory"), schemaProperty(QStringLiteral("string"), QStringLiteral("导出工程父目录（实际生成在 directory/projectName/ 下）")));
        p.insert(QStringLiteral("projectName"), schemaProperty(QStringLiteral("string"), QStringLiteral("工程名称（决定文件夹与 .eprj3 文件名）")));
        p.insert(QStringLiteral("widthMm"), schemaProperty(QStringLiteral("number"), QStringLiteral("可选：PCB 物理宽度（mm），省略时默认按长边 100mm 等比计算")));
        p.insert(QStringLiteral("heightMm"), schemaProperty(QStringLiteral("number"), QStringLiteral("可选：PCB 物理高度（mm），省略时按原图纵横比计算")));
        p.insert(QStringLiteral("simplifyContours"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：是否轻度简化像素轮廓以减小文件体积（默认 false）")));
        result.append(tool(QStringLiteral("eprj3_export"), QStringLiteral("导出嘉立创 EDA 专业版 .eprj3 文件夹工程"), p, QJsonArray{QStringLiteral("directory")}));
    }
    result.append(tool(QStringLiteral("app_state"), QStringLiteral("读取应用状态"), QJsonObject()));
    return result;
}

void McpServer::onConnection()
{
    while (m_server->hasPendingConnections()) {
        QTcpSocket *socket = m_server->nextPendingConnection();
        m_buffers.insert(socket, QByteArray());
        m_processing.insert(socket, false);
        const QMetaObject::Connection readyRead = connect(socket, &QTcpSocket::readyRead, this, [this, socket] { onReadyRead(socket); });
        m_readyReadConnections.insert(socket, readyRead);
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] { removeSocket(socket); socket->deleteLater(); });
    }
}

void McpServer::disableReadyRead(QTcpSocket *socket)
{
    // 处理期间停止继续读取，避免同一连接上的后续数据触发重入。
    if (!socket) return;
    const QMetaObject::Connection connection = m_readyReadConnections.take(socket);
    if (connection) QObject::disconnect(connection);
}

void McpServer::onReadyRead(QTcpSocket *socket)
{
    if (!socket || !m_buffers.contains(socket) || m_processing.value(socket))
        return;
    m_buffers[socket].append(socket->readAll());
    if (m_buffers[socket].size() > MaxRequestBytes + MaxHeaderBytes) {
        sendResponse(socket, 431, QByteArray("{\"error\":\"request too large\"}"));
        m_processing[socket] = true;
        disableReadyRead(socket);
        socket->disconnectFromHost();
        return;
    }
    const QByteArray &buffer = m_buffers[socket];
    const int headerEnd = buffer.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        if (buffer.size() > MaxHeaderBytes) {
            sendResponse(socket, 431, QByteArray("{\"error\":\"headers too large\"}"));
            m_processing[socket] = true;
            disableReadyRead(socket);
            socket->disconnectFromHost();
        }
        return;
    }
    if (headerEnd > MaxHeaderBytes) {
        sendResponse(socket, 431, QByteArray("{\"error\":\"headers too large\"}"));
        m_processing[socket] = true;
        disableReadyRead(socket);
        socket->disconnectFromHost();
        return;
    }
    const QByteArray headers = buffer.left(headerEnd);
    const QList<QByteArray> lines = headers.split('\n');
    qint64 contentLength = -1;
    for (QByteArray line : lines) {
        line = line.trimmed();
        if (line.size() > MaxLineBytes) {
            sendResponse(socket, 431, QByteArray("{\"error\":\"header line too large\"}"));
            m_processing[socket] = true;
            disableReadyRead(socket);
            socket->disconnectFromHost();
            return;
        }
        const int colon = line.indexOf(':');
        if (colon <= 0)
            continue;
        const QByteArray key = line.left(colon).trimmed().toLower();
        const QByteArray value = line.mid(colon + 1).trimmed();
        if (key == "content-length") {
            bool ok = false;
            contentLength = value.toLongLong(&ok);
            if (!ok || contentLength < 0 || contentLength > MaxRequestBytes) {
                sendResponse(socket, 413, QByteArray("{\"error\":\"invalid content length\"}"));
                m_processing[socket] = true;
                disableReadyRead(socket);
                socket->disconnectFromHost();
                return;
            }
        }
    }
    const QByteArray requestMethod = lines.value(0).trimmed().split(' ').value(0).toUpper();
    if (contentLength < 0) {
        if (requestMethod == "GET" || requestMethod == "OPTIONS")
            contentLength = 0;
        else {
            sendResponse(socket, 411, QByteArray("{\"error\":\"Content-Length required\"}"));
            m_processing[socket] = true;
            disableReadyRead(socket);
            socket->disconnectFromHost();
            return;
        }
    }
    if (buffer.size() < headerEnd + 4 + contentLength)
        return;
    const QByteArray request = buffer.left(headerEnd + 4 + contentLength);
    m_processing[socket] = true;
    disableReadyRead(socket);
    QTimer::singleShot(0, this, [this, socket, request] { processRequest(socket, request); });
}

void McpServer::processRequest(QTcpSocket *socket, const QByteArray &request)
{
    const int headerEnd = request.indexOf("\r\n\r\n");
    const QList<QByteArray> lines = request.left(headerEnd).split('\n');
    const QList<QByteArray> requestLine = lines.value(0).trimmed().split(' ');
    const QByteArray method = requestLine.value(0).toUpper();
    const QByteArray path = requestLine.value(1);
    QByteArray host;
    QByteArray origin;
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines.at(i).trimmed();
        const int colon = line.indexOf(':');
        if (colon <= 0) continue;
        const QByteArray key = line.left(colon).trimmed().toLower();
        const QByteArray value = line.mid(colon + 1).trimmed();
        if (key == "host") host = value;
        if (key == "origin") origin = value;
    }
    if (!isAllowedHost(host) || !isAllowedOrigin(origin)) {
        sendResponse(socket, 403, QByteArray("{\"error\":\"forbidden host or origin\"}"));
        socket->disconnectFromHost();
        return;
    }
    if (method == "OPTIONS") {
        sendResponse(socket, 204, QByteArray(), "Allow: POST, GET, OPTIONS\r\n");
        socket->disconnectFromHost();
        return;
    }
    if (path == "/health") {
        if (method != "GET") {
            sendResponse(socket, 405, QByteArray("{\"error\":\"method not allowed\"}"));
        } else {
            QJsonObject health;
            health.insert(QStringLiteral("ok"), true);
            health.insert(QStringLiteral("service"), QStringLiteral("mcp"));
            sendJson(socket, 200, health);
        }
        socket->disconnectFromHost();
        return;
    }
    if (path != "/mcp") {
        sendResponse(socket, 404, QByteArray("{\"error\":\"not found\"}"));
        socket->disconnectFromHost();
        return;
    }
    if (method == "GET") {
        sendResponse(socket, 405, QByteArray("{\"error\":\"method not allowed\"}"), "Allow: POST, OPTIONS\r\n");
        socket->disconnectFromHost();
        return;
    }
    if (method != "POST") {
        sendResponse(socket, 405, QByteArray("{\"error\":\"method not allowed\"}"));
        socket->disconnectFromHost();
        return;
    }
    const QByteArray body = request.mid(headerEnd + 4);
    QJsonParseError parseError;
    QJsonDocument document = QJsonDocument::fromJson(body, &parseError);
    if (document.isNull() || !document.isObject()) {
        sendJson(socket, 400, errorObject(QJsonValue(), -32700, QStringLiteral("Parse error")));
        socket->disconnectFromHost();
        return;
    }
    const QJsonObject rpc = document.object();
    const QJsonValue id = rpc.value(QStringLiteral("id"));
    const bool hasId = rpc.contains(QStringLiteral("id"));
    const QString rpcMethod = rpc.value(QStringLiteral("method")).toString();
    const QJsonValue paramsValue = rpc.value(QStringLiteral("params"));
    const QJsonObject params = paramsValue.isUndefined() ? QJsonObject() : paramsValue.toObject();
    if (!hasId) {
        // JSON-RPC notifications never invoke a tool handler and have no JSON body.
        sendResponse(socket, 202, QByteArray());
        socket->disconnectFromHost();
        return;
    }
    QJsonObject response;
    if (rpc.value(QStringLiteral("jsonrpc")).toString() != QStringLiteral("2.0") || rpcMethod.isEmpty() || (!paramsValue.isUndefined() && !paramsValue.isObject())) {
        response = errorObject(hasId ? id : QJsonValue(), -32600, QStringLiteral("Invalid Request"));
    } else if (!hasId) {
        // JSON-RPC notifications never invoke a tool handler and have no JSON body.
        sendResponse(socket, 202, QByteArray());
        socket->disconnectFromHost();
        return;
    } else if (rpcMethod == QStringLiteral("notifications/initialized")) {
        response = errorObject(id, -32600, QStringLiteral("Notification must not have an id"));
    } else if (rpcMethod == QStringLiteral("initialize")) {
        QString protocol = params.value(QStringLiteral("protocolVersion")).toString();
        if (protocol != QStringLiteral("2024-11-05") && protocol != QStringLiteral("2025-03-26") && protocol != QStringLiteral("2025-06-18"))
            protocol = QStringLiteral("2025-03-26");
        QJsonObject result;
        result.insert(QStringLiteral("protocolVersion"), protocol);
        QJsonObject capabilities;
        QJsonObject toolCapability;
        toolCapability.insert(QStringLiteral("listChanged"), false);
        capabilities.insert(QStringLiteral("tools"), toolCapability);
        result.insert(QStringLiteral("capabilities"), capabilities);
        QJsonObject serverInfo;
        serverInfo.insert(QStringLiteral("name"), AppInfo::name());
        serverInfo.insert(QStringLiteral("version"), AppInfo::versionString());
        result.insert(QStringLiteral("serverInfo"), serverInfo);
        response = resultObject(id, result);
    } else if (rpcMethod == QStringLiteral("ping")) {
        response = resultObject(id, QJsonObject());
    } else if (rpcMethod == QStringLiteral("tools/list")) {
        QJsonObject result;
        result.insert(QStringLiteral("tools"), tools());
        response = resultObject(id, result);
    } else if (rpcMethod == QStringLiteral("tools/call")) {
        const QString name = params.value(QStringLiteral("name")).toString();
        const QJsonValue argumentsValue = params.value(QStringLiteral("arguments"));
        if (name.isEmpty() || (!argumentsValue.isUndefined() && !argumentsValue.isObject())) {
            response = errorObject(id, -32602, QStringLiteral("Invalid params"));
        } else if (!m_handler) {
            response = errorObject(id, -32603, QStringLiteral("Handler unavailable"));
        } else {
            const QJsonObject arguments = argumentsValue.isUndefined() ? QJsonObject() : argumentsValue.toObject();
            const QJsonObject callResult = m_handler(name, arguments);
            response = resultObject(id, callResult);
        }
    } else if (!hasId) {
        socket->disconnectFromHost();
        return;
    } else {
        response = errorObject(id, -32601, QStringLiteral("Method not found"));
    }
    if (hasId || rpcMethod != QStringLiteral("notifications/initialized"))
        sendJson(socket, 200, response);
    socket->disconnectFromHost();
}

void McpServer::sendResponse(QTcpSocket *socket, int status, const QByteArray &body, const QByteArray &extraHeaders)
{
    if (!socket) return;
    const QByteArray reason = status == 200 ? "OK" : status == 204 ? "No Content" : status == 400 ? "Bad Request" : status == 403 ? "Forbidden" : status == 404 ? "Not Found" : status == 405 ? "Method Not Allowed" : status == 413 ? "Payload Too Large" : "Request Header Fields Too Large";
    QByteArray response = "HTTP/1.1 " + QByteArray::number(status) + " " + reason + "\r\nContent-Type: application/json; charset=utf-8\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n" + extraHeaders + "\r\n" + body;
    socket->write(response);
}

void McpServer::sendJson(QTcpSocket *socket, int status, const QJsonObject &json)
{
    sendResponse(socket, status, jsonBytes(json));
}

void McpServer::removeSocket(QTcpSocket *socket)
{
    m_buffers.remove(socket);
    m_processing.remove(socket);
}

bool McpServer::isAllowedHost(const QByteArray &hostHeader)
{
    QByteArray host = hostHeader.trimmed().toLower();
    if (host.startsWith('[')) {
        const int end = host.indexOf(']');
        host = end >= 0 ? host.mid(1, end - 1) : host;
        return host == "::1";
    }
    const int colon = host.lastIndexOf(':');
    if (colon > 0 && host.indexOf(':') == colon)
        host = host.left(colon);
    return host == "localhost" || host == "127.0.0.1" || host == "::1";
}

bool McpServer::isAllowedOrigin(const QByteArray &originHeader)
{
    if (originHeader.trimmed().isEmpty()) return true;
    QUrl origin(QString::fromLatin1(originHeader.trimmed()));
    if (!origin.isValid()) return false;
    const QString host = origin.host().toLower();
    return host == QStringLiteral("localhost") || host == QStringLiteral("127.0.0.1") || host == QStringLiteral("::1");
}

QJsonObject McpServer::errorObject(const QJsonValue &id, int code, const QString &message, const QJsonValue &data)
{
    QJsonObject error;
    error.insert(QStringLiteral("code"), code);
    error.insert(QStringLiteral("message"), message);
    if (!data.isUndefined()) error.insert(QStringLiteral("data"), data);
    QJsonObject result;
    result.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
    result.insert(QStringLiteral("id"), id);
    result.insert(QStringLiteral("error"), error);
    return result;
}

QJsonObject McpServer::resultObject(const QJsonValue &id, const QJsonObject &result)
{
    QJsonObject response;
    response.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
    response.insert(QStringLiteral("id"), id);
    response.insert(QStringLiteral("result"), result);
    return response;
}

QByteArray McpServer::jsonBytes(const QJsonObject &object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}
