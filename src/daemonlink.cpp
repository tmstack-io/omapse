#include "daemonlink.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>

namespace omapse {

namespace {

// デーモンがソケットを作ってから待ち受けを始めるまでの間に届いた接続は断られるので、少し置いて試し直す。
constexpr int kConnectAttempts = 5;
constexpr int kRetryIntervalMs = 200;

QJsonObject stringMapToJson(const QMap<QString, QString> &map) {
    QJsonObject obj;
    for (auto it = map.constBegin(); it != map.constEnd(); ++it)
        obj.insert(it.key(), it.value());
    return obj;
}

QMap<QString, QString> stringMapFromJson(const QJsonObject &obj) {
    QMap<QString, QString> map;
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
        map.insert(it.key(), it.value().toString());
    return map;
}

QStringList stringListFromJson(const QJsonValue &value) {
    QStringList list;
    for (const QJsonValue &item : value.toArray())
        list.append(item.toString());
    return list;
}

QByteArray line(const QJsonObject &message) {
    return QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
}

} // namespace

QString daemonSocketPath() {
    return QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/omapse.sock";
}

QJsonObject RuntimeState::toJson() const {
    QJsonObject devs;
    for (auto it = devices.constBegin(); it != devices.constEnd(); ++it) {
        const DetectedDevice &dev = it.value();
        QJsonObject d;
        d.insert("hardwareName", dev.hardwareName);
        d.insert("vendorId", dev.vendorId);
        d.insert("productId", dev.productId);
        d.insert("eventPaths", QJsonArray::fromStringList(dev.eventPaths));
        d.insert("unreadablePaths", QJsonArray::fromStringList(dev.unreadablePaths));
        d.insert("link", int(dev.link));
        d.insert("mouseAvailable", dev.mouseAvailable);
        devs.insert(it.key(), d);
    }
    QJsonObject obj;
    obj.insert("running", running);
    obj.insert("querying", querying);
    obj.insert("uinputWritable", permissions.uinputWritable);
    obj.insert("unreadableDeviceIds", QJsonArray::fromStringList(permissions.unreadableDeviceIds));
    obj.insert("dockStatus", int(dockStatus));
    obj.insert("dockError", dockError);
    obj.insert("unsupportedDockProductId", unsupportedDockProductId);
    obj.insert("lastError", lastError);
    obj.insert("devices", devs);
    obj.insert("attachedPlates", stringMapToJson(attachedPlates));
    obj.insert("profiles", stringMapToJson(profiles));
    return obj;
}

RuntimeState RuntimeState::fromJson(const QJsonObject &obj) {
    RuntimeState state;
    state.known = true;
    state.running = obj.value("running").toBool();
    state.querying = obj.value("querying").toBool();
    state.permissions.uinputWritable = obj.value("uinputWritable").toBool();
    state.permissions.unreadableDeviceIds = stringListFromJson(obj.value("unreadableDeviceIds"));
    state.dockStatus = DockStatus(obj.value("dockStatus").toInt());
    state.dockError = obj.value("dockError").toString();
    state.unsupportedDockProductId = uint16_t(obj.value("unsupportedDockProductId").toInt());
    state.lastError = obj.value("lastError").toString();
    const QJsonObject devs = obj.value("devices").toObject();
    for (auto it = devs.constBegin(); it != devs.constEnd(); ++it) {
        const QJsonObject d = it.value().toObject();
        DetectedDevice dev;
        dev.deviceId = it.key();
        dev.hardwareName = d.value("hardwareName").toString();
        dev.vendorId = uint16_t(d.value("vendorId").toInt());
        dev.productId = uint16_t(d.value("productId").toInt());
        dev.eventPaths = stringListFromJson(d.value("eventPaths"));
        dev.unreadablePaths = stringListFromJson(d.value("unreadablePaths"));
        dev.link = DeviceLink(d.value("link").toInt());
        dev.mouseAvailable = d.value("mouseAvailable").toBool();
        state.devices.insert(it.key(), dev);
    }
    state.attachedPlates = stringMapFromJson(obj.value("attachedPlates").toObject());
    state.profiles = stringMapFromJson(obj.value("profiles").toObject());
    return state;
}

DaemonServer::DaemonServer(QObject *parent) : QObject(parent) {
    // 押されたボタンも流れるので、同じユーザーのプロセスだけがつなげるようにする。
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&m_server, &QLocalServer::newConnection, this, &DaemonServer::accept);
}

DaemonServer::~DaemonServer() {
    // 接続は、このオブジェクトのメンバーより後に壊れる。そのときの切断の知らせを受けない。
    for (QLocalSocket *socket : std::as_const(m_clients))
        socket->disconnect(this);
}

bool DaemonServer::listen(const QString &path, QString *error) {
    QLocalServer::removeServer(path);
    if (m_server.listen(path))
        return true;
    if (error)
        *error = m_server.errorString();
    return false;
}

void DaemonServer::publish(const RuntimeState &state) {
    QJsonObject message = state.toJson();
    message.insert("type", "state");
    const QByteArray payload = line(message);
    if (payload == m_state)
        return;
    m_state = payload;
    for (QLocalSocket *socket : std::as_const(m_clients))
        socket->write(m_state);
}

void DaemonServer::publishActivity(const QString &deviceId, const QString &controlId, bool pressed) {
    if (m_clients.isEmpty())
        return;
    const QByteArray payload = line(
        {{"type", "activity"}, {"device", deviceId}, {"control", controlId}, {"pressed", pressed}});
    for (QLocalSocket *socket : std::as_const(m_clients))
        socket->write(payload);
}

void DaemonServer::accept() {
    while (QLocalSocket *socket = m_server.nextPendingConnection()) {
        m_clients.append(socket);
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
            while (socket->canReadLine())
                handleLine(socket, socket->readLine());
        });
        connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
            m_clients.removeAll(socket);
            setPresence(socket, false);
            socket->deleteLater();
        });
        socket->write(m_state);
    }
}

void DaemonServer::handleLine(QLocalSocket *socket, const QByteArray &line) {
    const QJsonObject message = QJsonDocument::fromJson(line).object();
    const QString command = message.value("cmd").toString();
    if (command == "start")
        emit startRequested();
    else if (command == "stop")
        emit stopRequested();
    else if (command == "presence")
        setPresence(socket, message.value("wanted").toBool());
    else
        qWarning("omapse: unknown request from a client: %s", line.trimmed().constData());
}

void DaemonServer::setPresence(QLocalSocket *socket, bool wanted) {
    const bool before = !m_presence.isEmpty();
    if (wanted)
        m_presence.insert(socket);
    else
        m_presence.remove(socket);
    if (before != !m_presence.isEmpty())
        emit presenceWanted(!m_presence.isEmpty());
}

DaemonClient::DaemonClient(const QString &path, QObject *parent) : QObject(parent), m_path(path) {
    connect(&m_socket, &QLocalSocket::connected, this, &DaemonClient::connectedChanged);
    connect(&m_socket, &QLocalSocket::disconnected, this, &DaemonClient::connectedChanged);
    connect(&m_socket, &QLocalSocket::readyRead, this, [this] {
        while (m_socket.canReadLine()) {
            const QJsonObject message = QJsonDocument::fromJson(m_socket.readLine()).object();
            const QString type = message.value("type").toString();
            if (type == "state")
                emit stateReceived(RuntimeState::fromJson(message));
            else if (type == "activity")
                emit activity(message.value("device").toString(), message.value("control").toString(),
                              message.value("pressed").toBool());
        }
    });

    m_retry.setSingleShot(true);
    m_retry.setInterval(kRetryIntervalMs);
    connect(&m_retry, &QTimer::timeout, this, &DaemonClient::tryConnect);
    connect(&m_socket, &QLocalSocket::errorOccurred, this, [this] {
        if (m_socket.state() == QLocalSocket::UnconnectedState && --m_attempts > 0)
            m_retry.start();
    });

    // デーモンが後から起動したら、ソケットが現れた知らせでつなぐ。定期的には試さない。
    m_watcher.addPath(QFileInfo(m_path).absolutePath());
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        if (m_socket.state() != QLocalSocket::UnconnectedState)
            return;
        m_attempts = kConnectAttempts;
        tryConnect();
    });
    m_attempts = 1;
    tryConnect();
}

DaemonClient::~DaemonClient() {
    // ソケットが壊れるときの切断の知らせを受けない。
    m_socket.disconnect(this);
}

void DaemonClient::tryConnect() {
    if (m_socket.state() == QLocalSocket::UnconnectedState && QFile::exists(m_path))
        m_socket.connectToServer(m_path);
}

void DaemonClient::send(const QJsonObject &message) {
    if (connected())
        m_socket.write(line(message));
}

void DaemonClient::requestStart() {
    send({{"cmd", "start"}});
}

void DaemonClient::requestStop() {
    send({{"cmd", "stop"}});
}

void DaemonClient::requestPresence(bool wanted) {
    send({{"cmd", "presence"}, {"wanted", wanted}});
}

bool DaemonClient::answers(const QString &path) {
    QLocalSocket socket;
    socket.connectToServer(path);
    return socket.waitForConnected(300);
}

} // namespace omapse
