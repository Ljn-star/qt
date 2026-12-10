#include "ServerWorker.h"

#include <QDateTime>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMetaObject>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>

namespace {
constexpr int kMaxPendingPackets = 256;
constexpr int kMaxBufferedBytes = 256 * 1024;
constexpr int kMaxSeenMessageIds = 4096;
}

PacketParseTask::PacketParseTask(quint64 clientId, const QByteArray &payload,
                                 QObject *parent)
    : QObject(parent),
      m_clientId(clientId),
      m_payload(payload)
{
}

void PacketParseTask::run()
{
    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(m_payload.trimmed(), &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        emit parsed(m_clientId, QJsonObject(),
                    QStringLiteral("JSON 格式错误：%1")
                        .arg(parseError.errorString()));
        return;
    }

    if (!document.isObject()) {
        emit parsed(m_clientId, QJsonObject(),
                    QStringLiteral("消息根节点必须是 JSON 对象"));
        return;
    }

    emit parsed(m_clientId, document.object(), QString());
}

ServerWorker::ServerWorker(QObject *parent)
    : QObject(parent),
      m_parsePermits(kMaxPendingPackets)
{
    m_parsePool.setMaxThreadCount(qMax(2, QThread::idealThreadCount()));
    qRegisterMetaType<QJsonObject>("QJsonObject");
}

ServerWorker::~ServerWorker()
{
    if (m_tcpServer) {
        m_tcpServer->close();
    }

    for (ClientContext *client : std::as_const(m_clients)) {
        if (client->socket) {
            client->socket->disconnect(this);
            client->socket->abort();
            client->socket->deleteLater();
        }
        delete client;
    }
    m_clients.clear();
}

void ServerWorker::ensureServerObject()
{
    if (m_tcpServer) {
        return;
    }

    m_tcpServer = new QTcpServer(this);
    connect(m_tcpServer, &QTcpServer::newConnection,
            this, &ServerWorker::handleNewConnection);
}

void ServerWorker::start(quint16 port)
{
    ensureServerObject();

    if (m_tcpServer->isListening()) {
        emit serverStateChanged(true,
                                QStringLiteral("服务端已运行，端口 %1")
                                    .arg(m_tcpServer->serverPort()));
        return;
    }

    if (!m_tcpServer->listen(QHostAddress::AnyIPv4, port)) {
        m_running = false;
        emit logMessage(QStringLiteral("[错误] 服务端启动失败：%1")
                            .arg(m_tcpServer->errorString()));
        emit serverStateChanged(
            false, QStringLiteral("启动失败：%1")
                       .arg(m_tcpServer->errorString()));
        return;
    }

    m_running = true;
    emit logMessage(
        QStringLiteral("[系统] 服务端监听地址 %1:%2，网络线程 %3")
            .arg(m_tcpServer->serverAddress().toString())
            .arg(m_tcpServer->serverPort())
            .arg(reinterpret_cast<quintptr>(QThread::currentThreadId())));
    emit serverStateChanged(true,
                            QStringLiteral("正在监听 0.0.0.0:%1")
                                .arg(m_tcpServer->serverPort()));
    broadcastUsers();
}

void ServerWorker::stop()
{
    if (!m_tcpServer || !m_tcpServer->isListening()) {
        m_running = false;
        emit serverStateChanged(false, QStringLiteral("服务端已停止"));
        return;
    }

    m_running = false;
    m_tcpServer->close();

    const QList<ClientContext *> clients = m_clients.values();
    for (ClientContext *client : clients) {
        if (!client->socket) {
            continue;
        }

        QJsonObject notice;
        notice.insert(QStringLiteral("type"), QStringLiteral("server_stopping"));
        notice.insert(QStringLiteral("text"),
                      QStringLiteral("服务端已关闭，请稍后重连"));
        sendObject(client->socket, notice);
        client->socket->disconnectFromHost();
    }

    emit logMessage(QStringLiteral("[系统] 服务端已停止，断开 %1 个客户端")
                        .arg(clients.size()));
    broadcastUsers();
    emit serverStateChanged(false, QStringLiteral("服务端已停止"));
}

void ServerWorker::handleNewConnection()
{
    while (m_tcpServer && m_tcpServer->hasPendingConnections()) {
        QTcpSocket *socket = m_tcpServer->nextPendingConnection();
        if (!socket) {
            continue;
        }

        auto *context = new ClientContext;
        context->id = m_nextClientId++;
        context->socket = socket;
        m_clients.insert(context->id, context);

        connect(socket, &QTcpSocket::readyRead, this,
                [this, clientId = context->id]() {
                    handleClientReadyRead(clientId);
                });
        connect(socket, &QTcpSocket::disconnected, this,
                [this, clientId = context->id]() {
                    handleClientDisconnected(clientId);
                });
        connect(socket, &QTcpSocket::errorOccurred, this,
                [this, clientId = context->id](
                    QAbstractSocket::SocketError) {
                    auto it = m_clients.find(clientId);
                    if (it != m_clients.end() && it.value()->socket) {
                        emit logMessage(
                            QStringLiteral("[错误] 客户端 #%1 网络异常：%2")
                                .arg(clientId)
                                .arg(it.value()->socket->errorString()));
                    }
                });

        const QString remote =
            QStringLiteral("%1:%2")
                .arg(socket->peerAddress().toString())
                .arg(socket->peerPort());
        emit logMessage(QStringLiteral("[网络] 新连接 #%1 %2")
                            .arg(context->id)
                            .arg(remote));
    }
}

void ServerWorker::handleClientReadyRead(quint64 clientId)
{
    auto it = m_clients.find(clientId);
    if (it == m_clients.end()) {
        return;
    }

    ClientContext *client = it.value();
    if (!client->socket) {
        return;
    }

    client->receiveBuffer.append(client->socket->readAll());
    if (client->receiveBuffer.size() > kMaxBufferedBytes) {
        client->receiveBuffer.clear();
        sendError(client->socket, QStringLiteral("单次消息过大，连接已断开"));
        client->socket->disconnectFromHost();
        return;
    }

    int newlineIndex = -1;
    while ((newlineIndex = client->receiveBuffer.indexOf('\n')) >= 0) {
        const QByteArray payload =
            client->receiveBuffer.left(newlineIndex).trimmed();
        client->receiveBuffer.remove(0, newlineIndex + 1);

        if (payload.isEmpty()) {
            continue;
        }

        if (!m_parsePermits.tryAcquire(1)) {
            emit logMessage(
                QStringLiteral("[警告] 客户端 #%1 消息积压，已限流")
                    .arg(clientId));
            sendError(client->socket,
                      QStringLiteral("服务器繁忙，请降低发送频率"));
            continue;
        }

        auto *task = new PacketParseTask(clientId, payload);
        connect(task, &PacketParseTask::parsed, this,
                &ServerWorker::handleParsedPacket,
                Qt::QueuedConnection);
        m_parsePool.start(task);
    }
}

void ServerWorker::handleClientDisconnected(quint64 clientId)
{
    auto it = m_clients.find(clientId);
    if (it == m_clients.end()) {
        return;
    }

    ClientContext *client = it.value();
    const QString name = client->userName;
    m_clients.erase(it);

    if (client->socket) {
        client->socket->deleteLater();
    }
    delete client;

    if (!name.isEmpty()) {
        emit logMessage(QStringLiteral("[用户] %1 已退出（连接 #%2）")
                            .arg(name)
                            .arg(clientId));
        broadcastUsers();
        broadcastSystem(QStringLiteral("%1 已离开聊天室").arg(name));
    } else {
        emit logMessage(QStringLiteral("[网络] 未登录连接 #%1 已关闭")
                            .arg(clientId));
    }
}

void ServerWorker::handleParsedPacket(quint64 clientId,
                                      const QJsonObject &packet,
                                      const QString &error)
{
    m_parsePermits.release(1);

    auto it = m_clients.find(clientId);
    if (it == m_clients.end()) {
        return;
    }

    if (!error.isEmpty()) {
        emit logMessage(QStringLiteral("[协议] 客户端 #%1：%2")
                            .arg(clientId)
                            .arg(error));
        sendError(it.value()->socket, error);
        return;
    }

    processPacket(clientId, packet);
}

void ServerWorker::processPacket(quint64 clientId,
                                 const QJsonObject &packet)
{
    auto it = m_clients.find(clientId);
    if (it == m_clients.end()) {
        return;
    }

    ClientContext *client = it.value();
    const QString type = packet.value(QStringLiteral("type")).toString();

    if (type == QStringLiteral("login")) {
        processLogin(client, packet);
        return;
    }

    if (client->userName.isEmpty()) {
        sendError(client->socket, QStringLiteral("请先登录再发送消息"));
        return;
    }

    if (type == QStringLiteral("message")) {
        processChatMessage(client, packet);
    } else if (type == QStringLiteral("ping")) {
        QJsonObject response;
        response.insert(QStringLiteral("type"), QStringLiteral("pong"));
        response.insert(QStringLiteral("timestamp"), timestamp());
        sendObject(client->socket, response);
    } else if (type == QStringLiteral("list_users")) {
        processUserListRequest(client);
    } else {
        sendError(client->socket,
                  QStringLiteral("未知消息类型：%1").arg(type));
    }
}

void ServerWorker::processLogin(ClientContext *client,
                                const QJsonObject &packet)
{
    if (!client->userName.isEmpty()) {
        sendError(client->socket, QStringLiteral("当前连接已经登录"));
        return;
    }

    const QString requestedName =
        packet.value(QStringLiteral("name")).toString().trimmed();
    QString reason;
    if (!validateUserName(requestedName, &reason)) {
        sendError(client->socket, reason);
        return;
    }

    if (isNameInUse(requestedName, client->id)) {
        sendError(client->socket,
                  QStringLiteral("用户名“%1”已在线").arg(requestedName));
        return;
    }

    client->userName = requestedName;
    QJsonObject response;
    response.insert(QStringLiteral("type"), QStringLiteral("login_ok"));
    response.insert(QStringLiteral("name"), requestedName);
    response.insert(QStringLiteral("serverTime"), timestamp());
    sendObject(client->socket, response);

    emit logMessage(QStringLiteral("[用户] %1 登录成功（连接 #%2）")
                        .arg(requestedName)
                        .arg(client->id));
    broadcastUsers();
    broadcastSystem(QStringLiteral("%1 加入了聊天室").arg(requestedName),
                    client->id);
}

void ServerWorker::processChatMessage(ClientContext *client,
                                      const QJsonObject &packet)
{
    const QString messageId =
        packet.value(QStringLiteral("clientMessageId")).toString();
    if (!messageId.isEmpty() && m_seenMessageIds.contains(messageId)) {
        QJsonObject duplicate;
        duplicate.insert(QStringLiteral("type"), QStringLiteral("ack"));
        duplicate.insert(QStringLiteral("clientMessageId"), messageId);
        duplicate.insert(QStringLiteral("accepted"), false);
        duplicate.insert(QStringLiteral("reason"),
                         QStringLiteral("重复消息已忽略"));
        sendObject(client->socket, duplicate);
        emit logMessage(
            QStringLiteral("[并发] 已拦截重复消息 %1，未再次广播")
                .arg(messageId));
        return;
    }

    if (!messageId.isEmpty()) {
        m_seenMessageIds.insert(messageId);
        m_messageIdOrder.append(messageId);
        if (m_messageIdOrder.size() > kMaxSeenMessageIds) {
            m_seenMessageIds.remove(m_messageIdOrder.takeFirst());
        }
    }

    const QString text =
        packet.value(QStringLiteral("text")).toString().trimmed();
    if (text.isEmpty() || text.size() > 2000) {
        sendError(client->socket,
                  QStringLiteral("消息内容长度必须在 1 到 2000 字之间"));
        return;
    }

    const QString scope =
        packet.value(QStringLiteral("scope")).toString(
            QStringLiteral("broadcast"));
    QJsonObject message;
    message.insert(QStringLiteral("type"), QStringLiteral("message"));
    message.insert(QStringLiteral("sender"), client->userName);
    message.insert(QStringLiteral("text"), text);
    message.insert(QStringLiteral("timestamp"), timestamp());
    message.insert(QStringLiteral("clientMessageId"), messageId);

    if (scope == QStringLiteral("private")) {
        const QString targetName =
            packet.value(QStringLiteral("target")).toString().trimmed();
        ClientContext *target = findClientByName(targetName);
        if (!target) {
            sendError(client->socket,
                      QStringLiteral("私聊对象“%1”不在线").arg(targetName));
            return;
        }

        message.insert(QStringLiteral("scope"), QStringLiteral("private"));
        message.insert(QStringLiteral("target"), target->userName);
        sendObject(client->socket, message);
        if (target != client) {
            sendObject(target->socket, message);
        }
        emit logMessage(
            QStringLiteral("[消息] %1 -> %2（私聊）：%3")
                .arg(client->userName, target->userName, text));
    } else {
        message.insert(QStringLiteral("scope"), QStringLiteral("broadcast"));
        int delivered = 0;
        for (ClientContext *recipient : std::as_const(m_clients)) {
            if (!recipient->userName.isEmpty()) {
                sendObject(recipient->socket, message);
                ++delivered;
            }
        }
        emit logMessage(
            QStringLiteral("[广播] %1 -> %2 位在线用户：%3")
                .arg(client->userName)
                .arg(delivered)
                .arg(text));
    }

    if (!messageId.isEmpty()) {
        QJsonObject ack;
        ack.insert(QStringLiteral("type"), QStringLiteral("ack"));
        ack.insert(QStringLiteral("clientMessageId"), messageId);
        ack.insert(QStringLiteral("accepted"), true);
        sendObject(client->socket, ack);
    }
}

void ServerWorker::processUserListRequest(ClientContext *client)
{
    QStringList users;
    for (const ClientContext *online : std::as_const(m_clients)) {
        if (!online->userName.isEmpty()) {
            users.append(online->userName);
        }
    }
    users.sort(Qt::CaseInsensitive);

    QJsonObject response;
    response.insert(QStringLiteral("type"), QStringLiteral("users"));
    response.insert(QStringLiteral("users"), QJsonArray::fromStringList(users));
    response.insert(QStringLiteral("online"), users.size());
    sendObject(client->socket, response);
}

void ServerWorker::broadcastUsers()
{
    QStringList users;
    for (const ClientContext *client : std::as_const(m_clients)) {
        if (!client->userName.isEmpty()) {
            users.append(client->userName);
        }
    }
    users.sort(Qt::CaseInsensitive);

    const QJsonArray userArray = QJsonArray::fromStringList(users);
    for (ClientContext *client : std::as_const(m_clients)) {
        if (client->userName.isEmpty()) {
            continue;
        }

        QJsonObject response;
        response.insert(QStringLiteral("type"), QStringLiteral("users"));
        response.insert(QStringLiteral("users"), userArray);
        response.insert(QStringLiteral("online"), users.size());
        sendObject(client->socket, response);
    }

    emit usersChanged(users);
}

void ServerWorker::broadcastSystem(const QString &text,
                                   quint64 exceptClientId)
{
    QJsonObject notice;
    notice.insert(QStringLiteral("type"), QStringLiteral("system"));
    notice.insert(QStringLiteral("text"), text);
    notice.insert(QStringLiteral("timestamp"), timestamp());

    for (ClientContext *client : std::as_const(m_clients)) {
        if (client->id != exceptClientId && !client->userName.isEmpty()) {
            sendObject(client->socket, notice);
        }
    }
}

void ServerWorker::sendObject(QTcpSocket *socket,
                              const QJsonObject &object)
{
    if (!socket || socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }

    socket->write(QJsonDocument(object).toJson(QJsonDocument::Compact));
    socket->write("\n");
}

void ServerWorker::sendError(QTcpSocket *socket, const QString &reason)
{
    QJsonObject response;
    response.insert(QStringLiteral("type"), QStringLiteral("error"));
    response.insert(QStringLiteral("reason"), reason);
    response.insert(QStringLiteral("timestamp"), timestamp());
    sendObject(socket, response);
}

bool ServerWorker::validateUserName(const QString &name,
                                    QString *reason) const
{
    if (name.isEmpty()) {
        *reason = QStringLiteral("用户名不能为空");
        return false;
    }
    if (name.size() > 20) {
        *reason = QStringLiteral("用户名不能超过 20 个字符");
        return false;
    }
    for (const QChar character : name) {
        if (character.category() == QChar::Other_Control) {
            *reason = QStringLiteral("用户名不能包含控制字符");
            return false;
        }
    }
    return true;
}

bool ServerWorker::isNameInUse(const QString &name,
                               quint64 exceptClientId) const
{
    for (const ClientContext *client : std::as_const(m_clients)) {
        if (client->id != exceptClientId && !client->userName.isEmpty()
            && client->userName.compare(name, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

ServerWorker::ClientContext *ServerWorker::findClientByName(
    const QString &name) const
{
    for (ClientContext *client : std::as_const(m_clients)) {
        if (!client->userName.isEmpty()
            && client->userName.compare(name, Qt::CaseInsensitive) == 0) {
            return client;
        }
    }
    return nullptr;
}

QString ServerWorker::timestamp() const
{
    return QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
}
