#ifndef MCPSERVER_H
#define MCPSERVER_H

#include <QObject>
#include <QJsonArray>
#include <QJsonObject>
#include <QHash>
#include <QSet>
#include <QByteArray>
#include <QMetaObject>
#include <functional>
#include <QElapsedTimer>

class QTcpServer;
class QTcpSocket;
class QTimer;

class McpServer : public QObject
{
    Q_OBJECT

public:
    using Handler = std::function<QJsonObject(const QString &, const QJsonObject &)>;

    explicit McpServer(QObject *parent = nullptr);

    bool start(quint16 port, Handler handler);
    void stop();
    bool isListening() const;
    quint16 port() const;
    int connectionCount() const;
    QString lastError() const { return m_lastError; }
    static QJsonArray tools();

private:
    void onConnection();
    void onReadyRead(QTcpSocket *socket);
    void processRequest(QTcpSocket *socket, const QByteArray &request);
    void sendResponse(QTcpSocket *socket, int status, const QByteArray &body,
                      const QByteArray &extraHeaders = QByteArray());
    void sendJson(QTcpSocket *socket, int status, const QJsonObject &json);
    void removeSocket(QTcpSocket *socket);
    // 关闭空闲过久的连接：只处理「不在处理中且缓冲区已空」的，避免打断长耗时工具调用。
    void sweepIdleConnections();
    void disableReadyRead(QTcpSocket *socket);
    void finishRequest(QTcpSocket *socket);

    static bool isAllowedHost(const QByteArray &hostHeader);
    static bool validateToolArguments(const QString &name, const QJsonObject &arguments,
                                      QString *errorMessage);
    static bool isAllowedOrigin(const QByteArray &originHeader);
    static QJsonObject errorObject(const QJsonValue &id, int code, const QString &message,
                                    const QJsonValue &data = QJsonValue());
    static QJsonObject resultObject(const QJsonValue &id, const QJsonObject &result);
    static QByteArray jsonBytes(const QJsonObject &object);

    QTcpServer *m_server = nullptr;
    Handler m_handler;
    QString m_lastError;
    quint16 m_port = 0;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    QHash<QTcpSocket *, bool> m_processing;
    QHash<QTcpSocket *, QMetaObject::Connection> m_readyReadConnections;
    // 已接受且服务未停止的连接。stop() 后清空，用于丢弃尚未执行的排队请求。
    QSet<QTcpSocket *> m_activeSockets;
    // 请求处理期间连接被关闭或服务被停止时，推迟到请求收尾再销毁，避免悬空指针。
    QSet<QTcpSocket *> m_closeWhenIdle;
    // 每个连接最后一次「读到数据 / 完成请求」的时刻，用于空闲超时。
    QHash<QTcpSocket *, QElapsedTimer> m_lastActivity;
    QTimer *m_idleTimer = nullptr;
    static constexpr int IdleTimeoutMs = 30000;
};

#endif // MCPSERVER_H
