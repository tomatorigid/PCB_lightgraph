#ifndef MCPSERVER_H
#define MCPSERVER_H

#include <QObject>
#include <QJsonArray>
#include <QJsonObject>
#include <QHash>
#include <QByteArray>
#include <QMetaObject>
#include <functional>

class QTcpServer;
class QTcpSocket;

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
    void disableReadyRead(QTcpSocket *socket);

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
};

#endif // MCPSERVER_H
