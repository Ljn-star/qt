#ifndef CLIENTWINDOW_H
#define CLIENTWINDOW_H

#include <QJsonObject>
#include <QMainWindow>

class QTcpSocket;

namespace Ui {
class ClientWindow;
}

class ClientWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit ClientWindow(QWidget *parent = nullptr);
    ~ClientWindow() override;

    void setConnectionDefaults(const QString &host, quint16 port,
                               const QString &name);
    bool connectNow();
    void scheduleAutoSend(const QString &text, const QString &target,
                          int delayMs);

public slots:
    void connectToServer();
    void disconnectFromServer();
    void sendCurrentMessage();

private slots:
    void handleConnected();
    void handleDisconnected();
    void handleReadyRead();
    void handleSocketError();
    void handleUserList(const QStringList &users);

private:
    void ensureSocket();
    void sendJson(const QJsonObject &object);
    void processServerObject(const QJsonObject &object);
    void appendSystemMessage(const QString &message,
                             const QString &color = QStringLiteral("#475569"));
    void appendChatMessage(const QJsonObject &message);
    void setConnectionState(bool connected, bool loggedIn);
    void resetConversationState();
    void setComboUsers(const QStringList &users);

    Ui::ClientWindow *ui;
    QTcpSocket *m_socket = nullptr;
    QByteArray m_receiveBuffer;
    QString m_userName;
    bool m_loggedIn = false;
    bool m_intentionalDisconnect = false;
};

#endif
