#include "ClientWindow.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QTimer>

int main(int argc, char *argv[])
{
    QApplication application(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Qt 多用户聊天室客户端"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("实验四多线程聊天室客户端"));
    parser.addHelpOption();
    QCommandLineOption hostOption(
        QStringLiteral("host"), QStringLiteral("服务器地址"),
        QStringLiteral("host"), QStringLiteral("127.0.0.1"));
    QCommandLineOption portOption(
        QStringLiteral("port"), QStringLiteral("服务器端口"),
        QStringLiteral("port"), QStringLiteral("45454"));
    QCommandLineOption nameOption(
        QStringLiteral("name"), QStringLiteral("登录用户名"),
        QStringLiteral("name"));
    QCommandLineOption connectOption(
        QStringLiteral("auto-connect"), QStringLiteral("自动连接"));
    QCommandLineOption sendOption(
        QStringLiteral("auto-send"), QStringLiteral("自动发送消息"),
        QStringLiteral("text"));
    QCommandLineOption targetOption(
        QStringLiteral("send-target"), QStringLiteral("自动消息接收者"),
        QStringLiteral("name"));
    QCommandLineOption sendDelayOption(
        QStringLiteral("send-delay"), QStringLiteral("消息发送延迟毫秒"),
        QStringLiteral("ms"), QStringLiteral("1800"));
    QCommandLineOption screenshotOption(
        QStringLiteral("screenshot"), QStringLiteral("自动窗口截图"),
        QStringLiteral("path"));
    QCommandLineOption screenshotDelayOption(
        QStringLiteral("screenshot-delay"),
        QStringLiteral("截图延迟毫秒"), QStringLiteral("ms"),
        QStringLiteral("3500"));
    QCommandLineOption quitOption(
        QStringLiteral("auto-quit-after"),
        QStringLiteral("自动退出延迟毫秒"), QStringLiteral("ms"));
    QCommandLineOption disconnectOption(
        QStringLiteral("auto-disconnect-after"),
        QStringLiteral("自动断开延迟毫秒"), QStringLiteral("ms"));

    parser.addOption(hostOption);
    parser.addOption(portOption);
    parser.addOption(nameOption);
    parser.addOption(connectOption);
    parser.addOption(sendOption);
    parser.addOption(targetOption);
    parser.addOption(sendDelayOption);
    parser.addOption(screenshotOption);
    parser.addOption(screenshotDelayOption);
    parser.addOption(quitOption);
    parser.addOption(disconnectOption);
    parser.process(application);

    ClientWindow window;
    window.setConnectionDefaults(
        parser.value(hostOption),
        static_cast<quint16>(parser.value(portOption).toUShort()),
        parser.value(nameOption));

    if (!parser.value(nameOption).isEmpty()) {
        window.setWindowTitle(
            QStringLiteral("聊天室客户端 - %1")
                .arg(parser.value(nameOption)));
    }
    window.show();

    if (parser.isSet(connectOption)) {
        QTimer::singleShot(250, &window, &ClientWindow::connectNow);
    }

    if (parser.isSet(sendOption)) {
        window.scheduleAutoSend(parser.value(sendOption),
                                parser.value(targetOption),
                                parser.value(sendDelayOption).toInt());
    }

    if (parser.isSet(screenshotOption)) {
        const QString path = parser.value(screenshotOption);
        const int delay = parser.value(screenshotDelayOption).toInt();
        QTimer::singleShot(delay, &window, [&window, path]() {
            QDir().mkpath(QFileInfo(path).absolutePath());
            window.grab().save(path);
        });
    }

    if (parser.isSet(disconnectOption)) {
        QTimer::singleShot(parser.value(disconnectOption).toInt(),
                           &window, &ClientWindow::disconnectFromServer);
    }

    if (parser.isSet(quitOption)) {
        QTimer::singleShot(parser.value(quitOption).toInt(),
                           &window, &QWidget::close);
    }

    return application.exec();
}
