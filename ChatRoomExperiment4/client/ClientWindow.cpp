#include "ClientWindow.h"
#include "ui_ClientWindow.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QTimer>
#include <QUuid>

ClientWindow::ClientWindow(QWidget *parent)
    : QMainWindow(parent),
      ui(new Ui::ClientWindow)
{
    ui->setupUi(this);
    ui->hostEdit->setText(QStringLiteral("127.0.0.1"));
    ui->portSpinBox->setValue(45454);
    ui->disconnectButton->setEnabled(false);
    ui->sendButton->setEnabled(false);
    setConnectionState(false, false);

    connect(ui->connectButton, &QPushButton::clicked,
            this, &ClientWindow::connectToServer);
    connect(ui->disconnectButton, &QPushButton::clicked,
            this, &ClientWindow::disconnectFromServer);
    connect(ui->sendButton, &QPushButton::clicked,
            this, &ClientWindow::sendCurrentMessage);
    connect(ui->messageEdit, &QLineEdit::returnPressed,
            this, &ClientWindow::sendCurrentMessage);
}

ClientWindow::~ClientWindow()
{
    if (m_socket) {
        m_intentionalDisconnect = true;
        m_socket->disconnectFromHost();
        m_socket->deleteLater();
    }
    delete ui;
}

void ClientWindow::setConnectionDefaults(const QString &host,
                                        quint16 port,
                                        const QString &name)
{
    ui->hostEdit->setText(host);
    ui->portSpinBox->setValue(port);
    ui->nameEdit->setText(name);
}

bool ClientWindow::connectNow()
{
    connectToServer();
    return true;
}

void ClientWindow::scheduleAutoSend(const QString &text,
                                    const QString &target,
                                    int delayMs)
{
    QTimer::singleShot(
        delayMs, this, [this, text, target]() {
            if (!m_loggedIn) {
                appendSystemMessage(
                    QStringLiteral("自动演示：尚未登录，发送已跳过"),
                    QStringLiteral("#b45309"));
                return;
            }

            if (target.isEmpty()) {
                ui->recipientCombo->setCurrentIndex(0);
            } else {
                const int index = ui->recipientCombo->findText(target);
                if (index >= 0) {
                    ui->recipientCombo->setCurrentIndex(index);
                }
            }
            ui->messageEdit->setText(text);
            sendCurrentMessage();
        });
}

void ClientWindow::ensureSocket()
{
    if (m_socket) {
        return;
    }

    m_socket = new QTcpSocket(this);
    connect(m_socket, &QTcpSocket::connected,
            this, &ClientWindow::handleConnected);
    connect(m_socket, &QTcpSocket::disconnected,
            this, &ClientWindow::handleDisconnected);
    connect(m_socket, &QTcpSocket::readyRead,
            this, &ClientWindow::handleReadyRead);
    connect(m_socket, &QTcpSocket::errorOccurred,
            this, &ClientWindow::handleSocketError);
}

void ClientWindow::connectToServer()
{
    ensureSocket();

    const QString name = ui->nameEdit->text().trimmed();
    if (name.isEmpty()) {
        appendSystemMessage(QStringLiteral("请输入用户名"),
                            QStringLiteral("#b91c1c"));
        ui->nameEdit->setFocus();
        return;
    }
    if (name.size() > 20) {
        appendSystemMessage(QStringLiteral("用户名不能超过 20 个字符"),
                            QStringLiteral("#b91c1c"));
        return;
    }

    const QString host = ui->hostEdit->text().trimmed();
    if (host.isEmpty()) {
        appendSystemMessage(QStringLiteral("请输入服务器地址"),
                            QStringLiteral("#b91c1c"));
        return;
    }

    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_intentionalDisconnect = true;
        m_socket->abort();
    }

    m_userName = name;
    m_intentionalDisconnect = false;
    m_loggedIn = false;
    resetConversationState();
    ui->connectButton->setEnabled(false);
    ui->disconnectButton->setEnabled(true);
    ui->statusLabel->setText(
        QStringLiteral("正在连接 %1:%2 ...")
            .arg(host)
            .arg(ui->portSpinBox->value()));
    ui->statusLabel->setStyleSheet(
        QStringLiteral("color:#b45309;font-weight:600;"));
    appendSystemMessage(
        QStringLiteral("正在连接 %1:%2 ...")
            .arg(host)
            .arg(ui->portSpinBox->value()));

    m_socket->connectToHost(host,
                            static_cast<quint16>(ui->portSpinBox->value()));
}

void ClientWindow::disconnectFromServer()
{
    m_intentionalDisconnect = true;
    if (m_socket
        && m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->disconnectFromHost();
    } else {
        handleDisconnected();
    }
}

void ClientWindow::handleConnected()
{
    appendSystemMessage(QStringLiteral("TCP 连接成功，正在登录 ..."));
    QJsonObject login;
    login.insert(QStringLiteral("type"), QStringLiteral("login"));
    login.insert(QStringLiteral("name"), m_userName);
    sendJson(login);
}

void ClientWindow::handleDisconnected()
{
    const bool wasLoggedIn = m_loggedIn;
    m_loggedIn = false;
    setConnectionState(false, false);
    ui->usersList->clear();
    setComboUsers(QStringList());

    if (m_intentionalDisconnect) {
        appendSystemMessage(QStringLiteral("已断开与服务器的连接"));
        ui->statusLabel->setText(QStringLiteral("未连接"));
        ui->statusLabel->setStyleSheet(
            QStringLiteral("color:#64748b;font-weight:600;"));
    } else {
        appendSystemMessage(
            QStringLiteral("与服务器的连接意外断开，可点击“连接”重连"),
            QStringLiteral("#b91c1c"));
        ui->statusLabel->setText(QStringLiteral("连接断开"));
        ui->statusLabel->setStyleSheet(
            QStringLiteral("color:#b91c1c;font-weight:600;"));
    }

    if (wasLoggedIn) {
        m_userName.clear();
    }
}

void ClientWindow::handleReadyRead()
{
    if (!m_socket) {
        return;
    }

    m_receiveBuffer.append(m_socket->readAll());
    if (m_receiveBuffer.size() > 512 * 1024) {
        appendSystemMessage(QStringLiteral("收到异常大量数据，连接已关闭"),
                            QStringLiteral("#b91c1c"));
        m_intentionalDisconnect = true;
        m_socket->abort();
        return;
    }

    int newlineIndex = -1;
    while ((newlineIndex = m_receiveBuffer.indexOf('\n')) >= 0) {
        const QByteArray payload =
            m_receiveBuffer.left(newlineIndex).trimmed();
        m_receiveBuffer.remove(0, newlineIndex + 1);
        if (payload.isEmpty()) {
            continue;
        }

        QJsonParseError error;
        const QJsonDocument document =
            QJsonDocument::fromJson(payload, &error);
        if (error.error != QJsonParseError::NoError
            || !document.isObject()) {
            appendSystemMessage(
                QStringLiteral("无法解析服务器消息：%1")
                    .arg(error.errorString()),
                QStringLiteral("#b91c1c"));
            continue;
        }
        processServerObject(document.object());
    }
}

void ClientWindow::processServerObject(const QJsonObject &object)
{
    const QString type = object.value(QStringLiteral("type")).toString();

    if (type == QStringLiteral("login_ok")) {
        m_loggedIn = true;
        setConnectionState(true, true);
        ui->statusLabel->setText(
            QStringLiteral("已登录：%1").arg(m_userName));
        ui->statusLabel->setStyleSheet(
            QStringLiteral("color:#047857;font-weight:600;"));
        appendSystemMessage(
            QStringLiteral("登录成功，当前用户：%1").arg(m_userName),
            QStringLiteral("#047857"));
    } else if (type == QStringLiteral("users")) {
        QStringList users;
        const QJsonArray array =
            object.value(QStringLiteral("users")).toArray();
        for (const QJsonValue &value : array) {
            users.append(value.toString());
        }
        handleUserList(users);
    } else if (type == QStringLiteral("message")) {
        appendChatMessage(object);
    } else if (type == QStringLiteral("system")) {
        appendSystemMessage(
            object.value(QStringLiteral("text")).toString(),
            QStringLiteral("#2563eb"));
    } else if (type == QStringLiteral("error")) {
        const QString reason =
            object.value(QStringLiteral("reason")).toString();
        appendSystemMessage(QStringLiteral("服务器提示：%1").arg(reason),
                            QStringLiteral("#b91c1c"));
        ui->statusLabel->setText(reason);
        ui->statusLabel->setStyleSheet(
            QStringLiteral("color:#b91c1c;font-weight:600;"));
        if (reason.contains(QStringLiteral("登录"))
            || reason.contains(QStringLiteral("用户名"))) {
            m_intentionalDisconnect = true;
            m_socket->abort();
        }
    } else if (type == QStringLiteral("server_stopping")) {
        appendSystemMessage(
            object.value(QStringLiteral("text")).toString(),
            QStringLiteral("#b45309"));
    } else if (type == QStringLiteral("ack")) {
        if (!object.value(QStringLiteral("accepted")).toBool(true)) {
            appendSystemMessage(
                object.value(QStringLiteral("reason")).toString(),
                QStringLiteral("#b45309"));
        }
    } else if (type == QStringLiteral("pong")) {
        ui->statusLabel->setText(QStringLiteral("连接正常（心跳已返回）"));
        ui->statusLabel->setStyleSheet(
            QStringLiteral("color:#047857;font-weight:600;"));
    }
}

void ClientWindow::sendCurrentMessage()
{
    if (!m_loggedIn || !m_socket
        || m_socket->state() != QAbstractSocket::ConnectedState) {
        appendSystemMessage(QStringLiteral("尚未连接或登录，无法发送"),
                            QStringLiteral("#b91c1c"));
        return;
    }

    const QString text = ui->messageEdit->text().trimmed();
    if (text.isEmpty()) {
        return;
    }

    QJsonObject message;
    message.insert(QStringLiteral("type"), QStringLiteral("message"));
    message.insert(QStringLiteral("text"), text);
    message.insert(QStringLiteral("clientMessageId"),
                   QUuid::createUuid().toString(QUuid::WithoutBraces));

    const int index = ui->recipientCombo->currentIndex();
    if (index > 0) {
        message.insert(QStringLiteral("scope"),
                       QStringLiteral("private"));
        message.insert(QStringLiteral("target"),
                       ui->recipientCombo->currentText());
    } else {
        message.insert(QStringLiteral("scope"),
                       QStringLiteral("broadcast"));
    }

    sendJson(message);
    ui->messageEdit->clear();
    ui->messageEdit->setFocus();
}

void ClientWindow::handleSocketError()
{
    if (!m_socket || m_intentionalDisconnect) {
        return;
    }

    appendSystemMessage(
        QStringLiteral("网络错误：%1").arg(m_socket->errorString()),
        QStringLiteral("#b91c1c"));
    ui->statusLabel->setText(
        QStringLiteral("连接失败：%1").arg(m_socket->errorString()));
    ui->statusLabel->setStyleSheet(
        QStringLiteral("color:#b91c1c;font-weight:600;"));
}

void ClientWindow::handleUserList(const QStringList &users)
{
    ui->usersList->clear();
    ui->usersList->addItems(users);
    ui->onlineLabel->setText(
        QStringLiteral("在线用户：%1").arg(users.size()));

    QStringList selectable;
    for (const QString &user : users) {
        if (user.compare(m_userName, Qt::CaseInsensitive) != 0) {
            selectable.append(user);
        }
    }
    setComboUsers(selectable);
}

void ClientWindow::sendJson(const QJsonObject &object)
{
    if (!m_socket
        || m_socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }
    m_socket->write(
        QJsonDocument(object).toJson(QJsonDocument::Compact));
    m_socket->write("\n");
}

void ClientWindow::appendSystemMessage(const QString &message,
                                       const QString &color)
{
    const QString safe =
        message.toHtmlEscaped().replace(QStringLiteral("\n"),
                                        QStringLiteral("<br>"));
    ui->chatBrowser->append(
        QStringLiteral(
            "<div style='margin:7px 0;color:%1;'><b>[系统]</b> %2</div>")
            .arg(color, safe));
}

void ClientWindow::appendChatMessage(const QJsonObject &message)
{
    const QString sender =
        message.value(QStringLiteral("sender")).toString();
    const QString text =
        message.value(QStringLiteral("text")).toString().toHtmlEscaped()
            .replace(QStringLiteral("\n"), QStringLiteral("<br>"));
    const QString scope =
        message.value(QStringLiteral("scope")).toString();
    const QString time =
        message.value(QStringLiteral("timestamp")).toString();

    if (scope == QStringLiteral("private")) {
        const QString target =
            message.value(QStringLiteral("target")).toString();
        const bool outgoing =
            sender.compare(m_userName, Qt::CaseInsensitive) == 0;
        const QString direction =
            outgoing ? QStringLiteral("私聊 → %1").arg(target)
                     : QStringLiteral("私聊 ← %1").arg(sender);
        ui->chatBrowser->append(
            QStringLiteral(
                "<div style='margin:9px 0;padding:8px;background:#fff7ed;"
                "border-left:3px solid #f59e0b;'>"
                "<span style='color:#92400e;font-weight:600;'>[%1] %2</span>"
                "<div style='margin-top:4px;color:#1f2937;'>%3</div></div>")
                .arg(time, direction, text));
        return;
    }

    ui->chatBrowser->append(
        QStringLiteral(
            "<div style='margin:8px 0;'>"
            "<span style='color:#64748b;'>[%1]</span> "
            "<b style='color:#0f766e;'>%2</b>"
            "<div style='margin-top:3px;color:#1f2937;'>%3</div></div>")
            .arg(time, sender.toHtmlEscaped(), text));
}

void ClientWindow::setConnectionState(bool connected, bool loggedIn)
{
    ui->connectButton->setEnabled(!connected);
    ui->disconnectButton->setEnabled(connected);
    ui->hostEdit->setEnabled(!connected);
    ui->portSpinBox->setEnabled(!connected);
    ui->nameEdit->setEnabled(!connected);
    ui->sendButton->setEnabled(loggedIn);
    ui->messageEdit->setEnabled(loggedIn);
    ui->recipientCombo->setEnabled(loggedIn);
}

void ClientWindow::resetConversationState()
{
    m_receiveBuffer.clear();
    ui->chatBrowser->clear();
    ui->usersList->clear();
    ui->onlineLabel->setText(QStringLiteral("在线用户：0"));
    setComboUsers(QStringList());
}

void ClientWindow::setComboUsers(const QStringList &users)
{
    const QString previous = ui->recipientCombo->currentText();
    ui->recipientCombo->blockSignals(true);
    ui->recipientCombo->clear();
    ui->recipientCombo->addItem(QStringLiteral("所有人（广播）"));
    ui->recipientCombo->addItems(users);
    const int index = ui->recipientCombo->findText(previous);
    ui->recipientCombo->setCurrentIndex(index >= 0 ? index : 0);
    ui->recipientCombo->blockSignals(false);
}
