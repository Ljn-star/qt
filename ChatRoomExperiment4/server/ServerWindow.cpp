#include "ServerWindow.h"
#include "ui_ServerWindow.h"
#include "ServerWorker.h"

#include <QCloseEvent>
#include <QDateTime>
#include <QFile>
#include <QMetaObject>
#include <QThread>
#include <QTextStream>

ServerWindow::ServerWindow(QWidget *parent)
    : QMainWindow(parent),
      ui(new Ui::ServerWindow)
{
    ui->setupUi(this);
    ui->portSpinBox->setValue(45454);
    ui->stopButton->setEnabled(false);
    setStatusText(QStringLiteral("服务端未启动"), QStringLiteral("#b45309"));

    connect(ui->startButton, &QPushButton::clicked,
            this, &ServerWindow::startServer);
    connect(ui->stopButton, &QPushButton::clicked,
            this, &ServerWindow::stopServer);
}

ServerWindow::~ServerWindow()
{
    if (m_workerThread && m_workerThread->isRunning()) {
        if (m_worker) {
            QMetaObject::invokeMethod(m_worker, "stop",
                                      Qt::BlockingQueuedConnection);
        }
        m_workerThread->quit();
        m_workerThread->wait(3000);
    }
    delete ui;
}

void ServerWindow::setStartupPort(quint16 port)
{
    ui->portSpinBox->setValue(port);
}

void ServerWindow::enableLogFile(const QString &path)
{
    if (m_logFile) {
        return;
    }
    m_logFile = new QFile(path, this);
    if (!m_logFile->open(QIODevice::WriteOnly | QIODevice::Text
                         | QIODevice::Append)) {
        delete m_logFile;
        m_logFile = nullptr;
    }
}

bool ServerWindow::startServerNow()
{
    if (!m_worker) {
        createWorkerIfNeeded();
    }
    if (!m_worker || !m_workerThread->isRunning()) {
        return false;
    }

    QMetaObject::invokeMethod(
        m_worker, "start", Qt::QueuedConnection,
        Q_ARG(quint16, static_cast<quint16>(ui->portSpinBox->value())));
    return true;
}

void ServerWindow::startServer()
{
    if (!startServerNow()) {
        appendLog(QStringLiteral("[错误] 服务线程启动失败"));
    }
}

void ServerWindow::stopServer()
{
    if (!m_worker || !m_workerThread || !m_workerThread->isRunning()) {
        setStatusText(QStringLiteral("服务端已停止"),
                      QStringLiteral("#64748b"));
        return;
    }

    QMetaObject::invokeMethod(m_worker, "stop", Qt::QueuedConnection);
}

void ServerWindow::closeEvent(QCloseEvent *event)
{
    if (m_workerThread && m_workerThread->isRunning() && m_worker) {
        m_closing = true;
        QMetaObject::invokeMethod(m_worker, "stop",
                                  Qt::BlockingQueuedConnection);
        m_workerThread->quit();
        m_workerThread->wait(3000);
    }
    event->accept();
}

void ServerWindow::appendLog(const QString &message)
{
    const QString line =
        QStringLiteral("[%1] %2")
            .arg(QDateTime::currentDateTime().toString(
                     QStringLiteral("HH:mm:ss")),
                 message);
    ui->logEdit->appendPlainText(line);

    if (m_logFile && m_logFile->isOpen()) {
        QTextStream stream(m_logFile);
        stream << line << '\n';
        stream.flush();
    }
}

void ServerWindow::updateServerState(bool running,
                                     const QString &detail)
{
    ui->startButton->setEnabled(!running);
    ui->stopButton->setEnabled(running);
    ui->portSpinBox->setEnabled(!running);
    setStatusText(
        detail.isEmpty()
            ? (running ? QStringLiteral("服务端运行中")
                       : QStringLiteral("服务端已停止"))
            : detail,
        running ? QStringLiteral("#047857") : QStringLiteral("#b45309"));

    if (!m_closing) {
        appendLog(running ? QStringLiteral("[状态] %1").arg(detail)
                          : QStringLiteral("[状态] %1").arg(detail));
    }
}

void ServerWindow::updateUsers(const QStringList &users)
{
    ui->usersList->clear();
    ui->usersList->addItems(users);
    ui->userCountLabel->setText(
        QStringLiteral("在线用户：%1").arg(users.size()));
}

void ServerWindow::createWorkerIfNeeded()
{
    m_workerThread = new QThread(this);
    m_workerThread->setObjectName(QStringLiteral("ServerNetworkThread"));
    m_worker = new ServerWorker;
    m_worker->moveToThread(m_workerThread);

    connect(m_worker, &ServerWorker::logMessage,
            this, &ServerWindow::appendLog,
            Qt::QueuedConnection);
    connect(m_worker, &ServerWorker::serverStateChanged,
            this, &ServerWindow::updateServerState,
            Qt::QueuedConnection);
    connect(m_worker, &ServerWorker::usersChanged,
            this, &ServerWindow::updateUsers,
            Qt::QueuedConnection);
    connect(m_workerThread, &QThread::finished,
            m_worker, &QObject::deleteLater);
    connect(m_workerThread, &QThread::finished, this,
            [this]() {
                m_worker = nullptr;
                m_workerThread = nullptr;
            });

    m_workerThread->start();
}

void ServerWindow::setStatusText(const QString &text,
                                 const QString &color)
{
    ui->statusLabel->setText(text);
    ui->statusLabel->setStyleSheet(
        QStringLiteral("color:%1; font-weight:600;").arg(color));
}
