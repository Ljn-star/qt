#ifndef SERVERWORKER_H
#define SERVERWORKER_H

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QRunnable>
#include <QSemaphore>
#include <QSet>
#include <QStringList>
#include <QThreadPool>

class QTcpServer;
class QTcpSocket;

class PacketParseTask final : public QObject, public QRunnable
{
    Q_OBJECT

public:
    explicit PacketParseTask(quint64 clientId, const QByteArray &payload,
                             QObject *parent = nullptr);

    void run() override;

signals:
    void parsed(quint64 clientId, const QJsonObject &packet,
                const QString &error);

private:
    quint64 m_clientId;
    QByteArray m_payload;
};

class ServerWorker final : public QObject
{
    Q_OBJECT

public:
    explicit ServerWorker(QObject *parent = nullptr);
    ~ServerWorker() override;

public slots:
    void start(quint16 port);
    void stop();

signals:
    void logMessage(const QString &message);
    void serverStateChanged(bool running, const QString &detail);
    void usersChanged(const QStringList &users);

private slots:
    void handleNewConnection();
    void handleClientReadyRead(quint64 clientId);
    void handleClientDisconnected(quint64 clientId);
    void handleParsedPacket(quint64 clientId, const QJsonObject &packet,
                            const QString &error);

private:
    struct ClientContext
    {
        quint64 id = 0;
        QTcpSocket *socket = nullptr;
        QByteArray receiveBuffer;
        QString userName;
    };

    void ensureServerObject();
    void processPacket(quint64 clientId, const QJsonObject &packet);
    void processLogin(ClientContext *client, const QJsonObject &packet);
    void processChatMessage(ClientContext *client, const QJsonObject &packet);
    void processUserListRequest(ClientContext *client);
    void broadcastUsers();
    void broadcastSystem(const QString &text, quint64 exceptClientId = 0);
    void sendObject(QTcpSocket *socket, const QJsonObject &object);
    void sendError(QTcpSocket *socket, const QString &reason);
    bool validateUserName(const QString &name, QString *reason) const;
    bool isNameInUse(const QString &name, quint64 exceptClientId = 0) const;
    ClientContext *findClientByName(const QString &name) const;
    QString timestamp() const;

    QTcpServer *m_tcpServer = nullptr;
    QHash<quint64, ClientContext *> m_clients;
    quint64 m_nextClientId = 1;
    QThreadPool m_parsePool;
    QSemaphore m_parsePermits;
    QSet<QString> m_seenMessageIds;
    QStringList m_messageIdOrder;
    bool m_running = false;
};

#endif
