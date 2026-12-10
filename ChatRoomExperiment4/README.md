# Qt 多线程多用户聊天室

本工程与实验四配套，采用 Qt Widgets、QTcpServer、QTcpSocket、QThread、
QThreadPool 和 QSemaphore 实现。

## 构建

1. 使用 Qt Creator 打开 `ChatRoomExperiment4.pro`。
2. 选择 `Desktop Qt 6.11.2 MinGW 64-bit` 套件。
3. 依次构建 `ChatServer` 和 `ChatClient`。

## 协议

客户端与服务器使用 UTF-8 编码、JSON 对象、换行分隔的消息协议。

- 登录：`{"type":"login","name":"Alice"}`
- 广播：`{"type":"message","scope":"broadcast","text":"你好","clientMessageId":"..."}`
- 私聊：`{"type":"message","scope":"private","target":"Bob","text":"你好","clientMessageId":"..."}`
- 心跳：`{"type":"ping"}`

服务端会返回 `login_ok`、`users`、`message`、`system`、`error` 和 `pong`
等消息。
