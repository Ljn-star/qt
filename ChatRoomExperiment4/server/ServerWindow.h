#ifndef SERVERWINDOW_H
#define SERVERWINDOW_H

#include <QMainWindow>

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QFile;
class QThread;
class ServerWorker;

namespace Ui {
class ServerWindow;
}

class ServerWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit ServerWindow(QWidget *parent = nullptr);
    ~ServerWindow() override;

    void setStartupPort(quint16 port);
    void enableLogFile(const QString &path);
    bool startServerNow();

public slots:
    void startServer();
    void stopServer();

protected:
    void closeEvent(QCloseEvent *event) override;

private slots:
    void appendLog(const QString &message);
    void updateServerState(bool running, const QString &detail);
    void updateUsers(const QStringList &users);

private:
    void createWorkerIfNeeded();
    void setStatusText(const QString &text, const QString &color);

    Ui::ServerWindow *ui;
    QThread *m_workerThread = nullptr;
    ServerWorker *m_worker = nullptr;
    QFile *m_logFile = nullptr;
    bool m_closing = false;
};

#endif
