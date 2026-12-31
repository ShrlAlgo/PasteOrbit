#pragma once

#include <QImage>
#include <QObject>
#include <QString>

class QTcpServer;
class QTcpSocket;

// 局域网剪贴板同步服务：同时为手机浏览器网页与 iOS 快捷指令提供轻量 HTTP 接口。
class LanSyncService final : public QObject {
    Q_OBJECT
public:
    explicit LanSyncService(QString databasePath, QObject *parent = nullptr);
    ~LanSyncService() override;

    bool start(int preferredPort, const QString &token, QString *error = nullptr);
    void stop();
    bool isRunning() const;
    int port() const;
    QString token() const;
    QString baseUrl() const;
    QString webUrl() const;

    static QString generateToken();
    static QString preferredLanAddress();
    static QImage renderQrCode(const QString &text, int scale = 5, int quietZone = 2);

signals:
    void historyUpdated();
    void clipboardReceived(int kind, const QString &text, const QImage &image, const QStringList &files);

private:
    struct ConnectionState;

    void handleNewConnection();
    void handleReadyRead(QTcpSocket *socket);
    void processRequest(QTcpSocket *socket, const QByteArray &method, const QByteArray &target,
                        const QHash<QByteArray, QByteArray> &headers, const QByteArray &body);
    bool isAuthorized(const QHash<QByteArray, QByteArray> &headers, const QString &queryToken) const;
    bool saveTextItem(const QString &text);
    bool saveImageItem(const QByteArray &bytes, const QString &mimeType);
    bool saveFilesItem(const QStringList &paths);

    QString databasePath_;
    QString token_;
    QTcpServer *server_ = nullptr;
    int activeConnections_ = 0;
};
