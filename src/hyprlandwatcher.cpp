#include "hyprlandwatcher.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <algorithm>

HyprlandWatcher::HyprlandWatcher(QObject *parent, const QString &hyprctl, const QString &eventSocket,
                                 bool autoConnect)
    : QObject(parent) {
    const bool hasEnv = !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE");
    m_hyprctl = !hyprctl.isEmpty() ? hyprctl
              : (autoConnect && hasEnv) ? QStandardPaths::findExecutable("hyprctl")
                                        : QString();
    m_eventSocket = !eventSocket.isEmpty() ? eventSocket
                  : (autoConnect && hasEnv)
                        ? qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/"
                              + qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE") + "/.socket2.sock"
                        : QString();

    m_queryTimeout.setSingleShot(true);
    m_queryTimeout.setInterval(500);
    connect(&m_queryTimeout, &QTimer::timeout, &m_query, &QProcess::kill);
    connect(&m_query, &QProcess::errorOccurred, this, [this] { m_queryTimeout.stop(); });
    connect(&m_query, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_queryTimeout.stop();
        // 問い合わせの最中に届いた通知のほうが新しいので、そのときは結果を使わない。
        if (code == 0 && status == QProcess::NormalExit && !m_queryStale) {
            const QJsonObject obj = QJsonDocument::fromJson(m_query.readAllStandardOutput()).object();
            const QString cls = obj.value("class").toString();
            const QString title = obj.value("title").toString();
            if (!cls.isEmpty() || !title.isEmpty())
                updateActiveWindow(cls, title);
        }
        if (m_queryAgain) {
            m_queryAgain = false;
            refreshActiveWindow();
        }
    });

    m_clientsTimeout.setSingleShot(true);
    m_clientsTimeout.setInterval(500);
    connect(&m_clientsTimeout, &QTimer::timeout, &m_clientsQuery, &QProcess::kill);
    connect(&m_clientsQuery, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        // 起動できなかったときはfinishedが届かないので、ここで空の結果を返す。
        if (error != QProcess::FailedToStart)
            return;
        m_clientsTimeout.stop();
        emit clientsReceived({});
    });
    connect(&m_clientsQuery, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_clientsTimeout.stop();
        QList<QJsonObject> windows;
        if (code == 0 && status == QProcess::NormalExit) {
            const QJsonArray array = QJsonDocument::fromJson(m_clientsQuery.readAllStandardOutput()).array();
            for (const auto &value : array)
                windows.append(value.toObject());
        }
        // focusHistoryIDは、最近使ったウィンドウほど小さい。
        std::stable_sort(windows.begin(), windows.end(), [](const QJsonObject &a, const QJsonObject &b) {
            return a.value("focusHistoryID").toInt() < b.value("focusHistoryID").toInt();
        });
        QList<QPair<QString, QString>> clients;
        for (const auto &window : std::as_const(windows))
            clients.append({window.value("class").toString(), window.value("title").toString()});
        emit clientsReceived(clients);
    });

    m_layoutTimeout.setSingleShot(true);
    m_layoutTimeout.setInterval(500);
    connect(&m_layoutTimeout, &QTimer::timeout, &m_layoutQuery, &QProcess::kill);
    connect(&m_layoutQuery, &QProcess::errorOccurred, this, [this] { m_layoutTimeout.stop(); });
    connect(&m_layoutQuery, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_layoutTimeout.stop();
        if (code == 0 && status == QProcess::NormalExit) {
            const QJsonArray keyboards =
                QJsonDocument::fromJson(m_layoutQuery.readAllStandardOutput()).object().value("keyboards").toArray();
            QJsonObject keyboard = keyboards.isEmpty() ? QJsonObject() : keyboards.first().toObject();
            for (const auto &value : keyboards) {
                if (value.toObject().value("main").toBool())
                    keyboard = value.toObject();
            }
            if (!keyboard.isEmpty()) {
                omapse::KeyboardLayout layout;
                layout.rules = keyboard.value("rules").toString();
                layout.model = keyboard.value("model").toString();
                layout.layout = keyboard.value("layout").toString();
                layout.variant = keyboard.value("variant").toString();
                layout.options = keyboard.value("options").toString();
                layout.index = keyboard.value("active_layout_index").toInt();
                emit keyboardLayoutReceived(layout);
            }
        }
        if (m_layoutQueryAgain) {
            m_layoutQueryAgain = false;
            queryKeyboardLayout();
        }
    });

    connect(&m_socket, &QLocalSocket::readyRead, this, [this] {
        while (m_socket.canReadLine())
            handleEventLine(m_socket.readLine());
    });
    connect(&m_socket, &QLocalSocket::connected, this, [this] {
        m_reconnect.setInterval(1000);
        if (!m_connected) {
            m_connected = true;
            emit connectionChanged();
        }
        refreshActiveWindow();
        queryKeyboardLayout();
    });
    connect(&m_socket, &QLocalSocket::disconnected, this, [this] {
        if (m_connected) {
            m_connected = false;
            emit connectionChanged();
        }
        m_reconnect.start();
    });
    connect(&m_socket, &QLocalSocket::errorOccurred, this, [this] {
        if (m_connected) {
            m_connected = false;
            emit connectionChanged();
        }
        m_reconnect.start();
    });

    m_reconnect.setSingleShot(true);
    m_reconnect.setInterval(1000);
    connect(&m_reconnect, &QTimer::timeout, this, [this] {
        if (m_eventSocket.isEmpty())
            return;
        m_reconnect.setInterval(std::min(m_reconnect.interval() * 2, 60000));
        m_socket.abort();
        m_socket.connectToServer(m_eventSocket, QIODevice::ReadOnly);
    });

    if (!m_eventSocket.isEmpty())
        m_socket.connectToServer(m_eventSocket, QIODevice::ReadOnly);
    refreshActiveWindow();
    queryKeyboardLayout();
}

HyprlandWatcher::~HyprlandWatcher() {
    m_socket.disconnect();
    m_query.disconnect();
    m_clientsQuery.disconnect();
    m_layoutQuery.disconnect();
    for (QProcess *process : {&m_query, &m_clientsQuery, &m_layoutQuery}) {
        if (process->state() != QProcess::NotRunning) {
            process->kill();
            process->waitForFinished(1000);
        }
    }
}

void HyprlandWatcher::queryClients() {
    if (m_hyprctl.isEmpty()) {
        emit clientsReceived({});
        return;
    }
    // 問い合わせの最中なら、その結果を待つ。
    if (m_clientsQuery.state() != QProcess::NotRunning)
        return;
    m_clientsQuery.start(m_hyprctl, {"-j", "clients"});
    m_clientsTimeout.start();
}

void HyprlandWatcher::queryKeyboardLayout() {
    if (m_hyprctl.isEmpty())
        return;
    if (m_layoutQuery.state() != QProcess::NotRunning) {
        m_layoutQueryAgain = true;
        return;
    }
    m_layoutQuery.start(m_hyprctl, {"-j", "devices"});
    m_layoutTimeout.start();
}

void HyprlandWatcher::refreshActiveWindow() {
    if (m_hyprctl.isEmpty())
        return;
    if (m_query.state() != QProcess::NotRunning) {
        m_queryAgain = true;
        return;
    }
    m_queryStale = false;
    m_query.start(m_hyprctl, {"-j", "activewindow"});
    m_queryTimeout.start();
}

void HyprlandWatcher::handleEventLine(const QByteArray &line) {
    // 配列を切り替えたときと、設定を読み直したときは、配列が変わっているかもしれない。
    if (line.startsWith("activelayout>>") || line.startsWith("configreloaded>>")) {
        queryKeyboardLayout();
        return;
    }
    if (!line.startsWith("activewindow>>"))
        return;
    QByteArray payload = line.mid(14);
    while (payload.endsWith('\n') || payload.endsWith('\r'))
        payload.chop(1);
    const int comma = payload.indexOf(',');
    if (comma < 0)
        return;
    const QString cls = QString::fromUtf8(payload.left(comma));
    const QString title = QString::fromUtf8(payload.mid(comma + 1));
    m_queryStale = true;
    updateActiveWindow(cls, title);
}

void HyprlandWatcher::updateActiveWindow(const QString &windowClass, const QString &windowTitle) {
    if (m_windowClass == windowClass && m_windowTitle == windowTitle)
        return;
    m_windowClass = windowClass;
    m_windowTitle = windowTitle;
    emit activeWindowChanged(m_windowClass, m_windowTitle);
}
