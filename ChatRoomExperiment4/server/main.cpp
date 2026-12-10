#include "ServerWindow.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QTimer>

int main(int argc, char *argv[])
{
    QApplication application(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Qt 多用户聊天室服务端"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("实验四多线程聊天室服务端"));
    parser.addHelpOption();
    QCommandLineOption portOption(
        QStringLiteral("port"), QStringLiteral("监听端口"),
        QStringLiteral("port"));
    QCommandLineOption autoStartOption(
        QStringLiteral("auto-start"), QStringLiteral("启动后自动开始监听"));
    QCommandLineOption headlessOption(
        QStringLiteral("headless"), QStringLiteral("隐藏窗口运行"));
    QCommandLineOption logOption(
        QStringLiteral("log-file"), QStringLiteral("服务器日志文件"),
        QStringLiteral("path"));
    QCommandLineOption screenshotOption(
        QStringLiteral("screenshot"), QStringLiteral("自动窗口截图"),
        QStringLiteral("path"));
    QCommandLineOption screenshotDelayOption(
        QStringLiteral("screenshot-delay"),
        QStringLiteral("截图延迟毫秒"), QStringLiteral("ms"),
        QStringLiteral("4000"));
    QCommandLineOption quitOption(
        QStringLiteral("auto-quit-after"),
        QStringLiteral("自动退出延迟毫秒"), QStringLiteral("ms"));

    parser.addOption(portOption);
    parser.addOption(autoStartOption);
    parser.addOption(headlessOption);
    parser.addOption(logOption);
    parser.addOption(screenshotOption);
    parser.addOption(screenshotDelayOption);
    parser.addOption(quitOption);
    parser.process(application);

    ServerWindow window;
    const quint16 port =
        static_cast<quint16>(parser.value(portOption).toUShort() == 0
                                 ? 45454
                                 : parser.value(portOption).toUShort());
    window.setStartupPort(port);

    if (parser.isSet(logOption)) {
        const QString path = parser.value(logOption);
        QDir().mkpath(QFileInfo(path).absolutePath());
        window.enableLogFile(path);
    }

    if (parser.isSet(headlessOption)) {
        window.hide();
    } else {
        window.show();
    }

    if (parser.isSet(autoStartOption)) {
        QTimer::singleShot(250, &window, &ServerWindow::startServer);
    }

    if (parser.isSet(screenshotOption)) {
        const int delay = parser.value(screenshotDelayOption).toInt();
        const QString path = parser.value(screenshotOption);
        QTimer::singleShot(delay, &window, [&window, path]() {
            QDir().mkpath(QFileInfo(path).absolutePath());
            window.grab().save(path);
        });
    }

    if (parser.isSet(quitOption)) {
        const int delay = parser.value(quitOption).toInt();
        QTimer::singleShot(delay, &window, &QWidget::close);
    }

    return application.exec();
}
