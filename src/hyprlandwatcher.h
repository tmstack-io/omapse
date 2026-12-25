#pragma once

#include "keylayout.h"

#include <QList>
#include <QLocalSocket>
#include <QObject>
#include <QPair>
#include <QProcess>
#include <QString>
#include <QTimer>

// Hyprlandのフォーカス中のウィンドウを、イベントで追う。開始時と再接続時に
// `hyprctl -j activewindow`で1回問い合わせ、以後はHyprlandのイベントソケットに
// 届く`activewindow>>`の通知を待つ。定期的な問い合わせはしない。
// キーボードの配列も同じように、開始時と再接続時、配列や設定が変わった通知のたびに1回問い合わせる。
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
    /// 開いているウィンドウを`hyprctl -j clients`で1回問い合わせる。結果はclientsReceivedで届く。
    void queryClients();
    /// キーボードの配列を`hyprctl -j devices`で1回問い合わせる。結果はkeyboardLayoutReceivedで届く。
    void queryKeyboardLayout();

signals:
    void activeWindowChanged(const QString &windowClass, const QString &windowTitle);
    /// 開いているウィンドウのクラスとタイトル。最近使った順。問い合わせに失敗したら空。
    void clientsReceived(const QList<QPair<QString, QString>> &clients);
    /// 最後に使ったキーボード（なければ先頭のキーボード）の配列。問い合わせに失敗したら届かない。
    void keyboardLayoutReceived(const omapse::KeyboardLayout &layout);
    void connectionChanged();

private:
    void handleEventLine(const QByteArray &line);
    void updateActiveWindow(const QString &windowClass, const QString &windowTitle);

    QString m_hyprctl;
    QString m_eventSocket;
    QLocalSocket m_socket;
    QProcess m_query;
    QTimer m_queryTimeout;
    QProcess m_clientsQuery;
    QTimer m_clientsTimeout;
    QProcess m_layoutQuery;
    QTimer m_layoutTimeout;
    QTimer m_reconnect;
    QString m_windowClass;
    QString m_windowTitle;
    bool m_connected = false;
    bool m_queryAgain = false;
    bool m_queryStale = false; // 問い合わせの最中に、より新しい通知が届いた
    bool m_layoutQueryAgain = false;
};
