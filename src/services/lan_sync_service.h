#pragma once

#include "app_settings.h"

#include <QImage>
#include <QList>
#include <QObject>
#include <QString>

#include <functional>
#include <optional>

class QNetworkAccessManager;
class QTcpServer;
class QTcpSocket;
class QTimer;
class QUdpSocket;

// 局域网剪贴板同步服务：提供手机网页/快捷指令 HTTP 接口，以及已配对桌面端自动发现与后台互推。
class LanSyncService final : public QObject {
    Q_OBJECT
public:
    explicit LanSyncService(QString databasePath, QObject *parent = nullptr);
    ~LanSyncService() override;

    bool start(int preferredPort, const QString &token, const QString &deviceId = {}, QString *error = nullptr);
    void stop();
    bool isRunning() const;
    int port() const;
    QString token() const;
    QString deviceId() const;
    QString baseUrl() const;
    QString webUrl() const;

    void setPeers(const QList<LanSyncPeer> &peers);
    QList<LanSyncPeer> peers() const;
    void pushToPeers(int kind, const QString &text, const QByteArray &imageBytes, const QStringList &filePaths);

    static void requestPairWithRemote(const LanSyncPeer &remote, const LanSyncPeer &self, QObject *context,
                                      std::function<void(bool ok, const LanSyncPeer &resolved, const QString &error)> callback);
    static QString encodePairCode(const LanSyncPeer &peer);
    static std::optional<LanSyncPeer> decodePairCode(const QString &code);
    static QString generateToken();
    static QString generateDeviceId();
    static QString preferredLanAddress();
    static QImage renderQrCode(const QString &text, int scale = 5, int quietZone = 2);

signals:
    void historyUpdated();
    void clipboardReceived(int kind, const QString &text, const QImage &image, const QStringList &files);
    void peerPaired(const LanSyncPeer &peer);
    void peerEndpointUpdated(const QString &peerId, const QString &endpoint, const QString &name);

private:
    struct ConnectionState;

    void startDiscovery();
    void stopDiscovery();
    void sendDiscoveryBeacon();
    void handleDiscoveryDatagrams();
    void handleNewConnection();
    void handleReadyRead(QTcpSocket *socket);
    void processRequest(QTcpSocket *socket, const QByteArray &method, const QByteArray &target,
                        const QHash<QByteArray, QByteArray> &headers, const QByteArray &body);
    bool isAuthorized(const QHash<QByteArray, QByteArray> &headers, const QString &queryToken) const;
    bool saveTextItem(const QString &text, const QString &source = {});
    bool saveImageItem(const QByteArray &bytes, const QString &mimeType, const QString &source = {});
    bool saveFilesItem(const QStringList &paths, const QString &source = {});

    QString databasePath_;
    QString token_;
    QString deviceId_;
    QList<LanSyncPeer> peers_;
    QTcpServer *server_ = nullptr;
    QUdpSocket *discoverySocket_ = nullptr;
    QTimer *discoveryTimer_ = nullptr;
    QNetworkAccessManager *network_ = nullptr;
    int activeConnections_ = 0;
};
