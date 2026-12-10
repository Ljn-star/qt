TEMPLATE = subdirs
CONFIG += ordered

SUBDIRS += \
    ChatServer \
    ChatClient

ChatServer.file = server/ChatServer.pro
ChatClient.file = client/ChatClient.pro
