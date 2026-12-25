#pragma once

#include "evdevrunner.h"

#include <QByteArray>
#include <QFileSystemWatcher>
#include <QJsonObject>
#include <QList>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

// 機器に触るのはデーモン（`omapse daemon`）だけで、画面は設定ファイルを書き換えて、機器とリマップの
// 状態をデーモンから受け取る。ここにあるのは、その受け渡しに使うローカルソケットの両端。
// やり取りは1行1個のJSONで、設定そのものは通さない（双方が設定ファイルの変更を見て読み直す）。
namespace omapse {

/// デーモンが待ち受けるソケットの既定の場所。
QString daemonSocketPath();

/// 機器とリマップの状態。デーモンから画面へ、この形で送る。
struct RuntimeState {
    bool known = false; ///< 状態を得られているか。機器に触らないとき、デーモンにつながっていないときはfalse
    bool running = false;
    bool querying = false; ///< 機器への問い合わせの応答を待っている
    PermissionStatus permissions;
    DockStatus dockStatus = DockStatus::Absent;
    QString dockError;
    uint16_t unsupportedDockProductId = 0;
    QString lastError;
    QMap<QString, DetectedDevice> devices;  ///< つながっている機器。hidrawとスティックの経路は送らない
    QMap<QString, QString> attachedPlates;  ///< deviceId -> 付いているサイドパネル
    QMap<QString, QString> profiles;        ///< deviceId -> 使用中のプロファイル

    QJsonObject toJson() const;
    static RuntimeState fromJson(const QJsonObject &obj);
};

/// デーモン側の端。状態を画面へ配り、画面からの依頼をシグナルにする。
class DaemonServer : public QObject {
    Q_OBJECT

public:
    explicit DaemonServer(QObject *parent = nullptr);
    ~DaemonServer() override;

    /// 待ち受けを始める。前のデーモンが残したソケットがあれば消す。
    bool listen(const QString &path, QString *error = nullptr);
    /// 状態を、つながっている画面すべてへ送る。前回と同じなら送らない。
    void publish(const RuntimeState &state);
    void publishActivity(const QString &deviceId, const QString &controlId, bool pressed);

signals:
    void startRequested();
    void stopRequested();
    /// Dockのマウスの応答を確かめ続けてほしい画面が、いるかどうかが変わった。
    void presenceWanted(bool wanted);

private:
    void accept();
    void handleLine(QLocalSocket *socket, const QByteArray &line);
    void setPresence(QLocalSocket *socket, bool wanted);

    QLocalServer m_server;
    QList<QLocalSocket *> m_clients;
    QSet<QLocalSocket *> m_presence;
    QByteArray m_state;
};

/// 画面側の端。デーモンがいなければ、ソケットが現れるのを待ってつなぐ。
class DaemonClient : public QObject {
    Q_OBJECT

public:
    explicit DaemonClient(const QString &path, QObject *parent = nullptr);
    ~DaemonClient() override;

    bool connected() const { return m_socket.state() == QLocalSocket::ConnectedState; }
    void requestStart();
    void requestStop();
    void requestPresence(bool wanted);

    /// その場所でデーモンが応答するか。
    static bool answers(const QString &path);

signals:
    void connectedChanged();
    void stateReceived(const omapse::RuntimeState &state);
    void activity(const QString &deviceId, const QString &controlId, bool pressed);

private:
    void tryConnect();
    void send(const QJsonObject &message);

    QString m_path;
    QLocalSocket m_socket;
    QFileSystemWatcher m_watcher;
    QTimer m_retry;
    int m_attempts = 0;
};

} // namespace omapse
