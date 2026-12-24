#pragma once

#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QTimer>

// Hyprlandのフォーカス中のウィンドウを、イベントで追う。開始時と再接続時に
// `hyprctl -j activewindow`で1回問い合わせ、以後はHyprlandのイベントソケットに
// 届く`activewindow>>`の通知を待つ。定期的な問い合わせはしない。
class HyprlandWatcher : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString windowClass READ windowClass NOTIFY activeWindowChanged)
    Q_PROPERTY(QString windowTitle READ windowTitle NOTIFY activeWindowChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY connectionChanged)

public:
    explicit HyprlandWatcher(QObject *parent = nullptr, const QString &hyprctl = {},
                             const QString &eventSocket = {}, bool autoConnect = true);
    ~HyprlandWatcher() override;

    QString windowClass() const { return m_windowClass; }
    QString windowTitle() const { return m_windowTitle; }
    bool connected() const { return m_connected; }

    void refreshActiveWindow();

signals:
    void activeWindowChanged(const QString &windowClass, const QString &windowTitle);
    void connectionChanged();

private:
    void handleEventLine(const QByteArray &line);
    void updateActiveWindow(const QString &windowClass, const QString &windowTitle);

    QString m_hyprctl;
    QString m_eventSocket;
    QLocalSocket m_socket;
    QProcess m_query;
    QTimer m_queryTimeout;
    QTimer m_reconnect;
    QString m_windowClass;
    QString m_windowTitle;
    bool m_connected = false;
    bool m_queryAgain = false;
};
