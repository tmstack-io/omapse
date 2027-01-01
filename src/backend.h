#pragma once

#include "config.h"
#include "daemonlink.h"
#include "devices.h"
#include "evdevrunner.h"
#include "hyprlandwatcher.h"

#include <QFileSystemWatcher>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList devices READ devices NOTIFY stateChanged)
    Q_PROPERTY(QString selectedDeviceId READ selectedDeviceId NOTIFY stateChanged)
    Q_PROPERTY(bool selectedDeviceEnabled READ selectedDeviceEnabled NOTIFY stateChanged)
    Q_PROPERTY(QString selectedSidePlate READ selectedSidePlate NOTIFY stateChanged)
    Q_PROPERTY(QStringList availableSidePlates READ availableSidePlates NOTIFY stateChanged)
    Q_PROPERTY(QString attachedSidePlate READ attachedSidePlate NOTIFY stateChanged)
    Q_PROPERTY(QString activeStickMode READ activeStickMode NOTIFY stateChanged)
    Q_PROPERTY(int diagonalWidth READ diagonalWidth NOTIFY stateChanged)
    Q_PROPERTY(QString activeAnalogStick READ activeAnalogStick NOTIFY stateChanged)
    Q_PROPERTY(bool activeStickRotated READ activeStickRotated NOTIFY stateChanged)
    Q_PROPERTY(QStringList availableStickModes READ availableStickModes NOTIFY stateChanged)
    Q_PROPERTY(bool autoSwitch READ autoSwitch NOTIFY stateChanged)
    Q_PROPERTY(int dpiMax READ dpiMax NOTIFY stateChanged)
    Q_PROPERTY(QVariantList dpiStages READ dpiStages NOTIFY stateChanged)
    Q_PROPERTY(int dpiStage READ dpiStage NOTIFY stateChanged)

    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY stateChanged)
    Q_PROPERTY(QString editProfileId READ editProfileId NOTIFY stateChanged)
    Q_PROPERTY(QString editProfileName READ editProfileName NOTIFY stateChanged)
    Q_PROPERTY(QStringList editProfileRules READ editProfileRules NOTIFY stateChanged)
    Q_PROPERTY(bool editProfileIsDefault READ editProfileIsDefault NOTIFY stateChanged)
    Q_PROPERTY(QString inUseProfileId READ inUseProfileId NOTIFY stateChanged)

    Q_PROPERTY(QVariantList controls READ controls NOTIFY stateChanged)
    Q_PROPERTY(QString selectedControlId READ selectedControlId NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap selectedControl READ selectedControl NOTIFY stateChanged)
    Q_PROPERTY(QString activeControlId READ activeControlId NOTIFY activityChanged)

    Q_PROPERTY(QVariantList keyOptions READ keyOptions NOTIFY stateChanged)
    Q_PROPERTY(bool hypershiftLayer READ hypershiftLayer NOTIFY stateChanged)
    Q_PROPERTY(bool hasHypershiftButton READ hasHypershiftButton NOTIFY stateChanged)

    Q_PROPERTY(QString activeWindowClass READ activeWindowClass NOTIFY windowChanged)
    Q_PROPERTY(bool hyprlandConnected READ hyprlandConnected NOTIFY windowChanged)
    Q_PROPERTY(QVariantList openApps READ openApps NOTIFY openAppsChanged)

    Q_PROPERTY(bool remapperRunning READ remapperRunning NOTIFY engineChanged)
    Q_PROPERTY(QStringList problems READ problems NOTIFY engineChanged)
    Q_PROPERTY(int remappedCount READ remappedCount NOTIFY stateChanged)

public:
    /// 機器との関わり方。
    enum class Mode {
        Detached, ///< 機器にもデーモンにも触らない。テスト用
        Hardware, ///< 自分で機器を読み書きする。デーモンと、デーモンがいないときのCLI
        Client,   ///< 機器には触らず、状態をデーモンから受け取る。画面と、デーモンがいるときのCLI
    };

    explicit Backend(const QString &configPath = {}, Mode mode = Mode::Client, QObject *parent = nullptr,
                     const QString &hyprctl = {}, const QString &hyprlandSocket = {},
                     const QString &daemonSocket = {});

    QVariantList devices() const;
    QString selectedDeviceId() const { return m_selectedDeviceId; }
    bool selectedDeviceEnabled() const;
    QString selectedSidePlate() const;
    QStringList availableSidePlates() const;
    /// 選んでいる機器に付いているサイドパネル。"2"・"6"・"12"、付いていなければ"none"、分からなければ空。
    QString attachedSidePlate() const;
    QString activeStickMode() const;
    /// 編集中のプロファイルで斜め入力とする角度の幅（度）。
    int diagonalWidth() const;
    QString activeAnalogStick() const;
    bool activeStickRotated() const;
    QStringList availableStickModes() const;
    bool autoSwitch() const;
    /// 選んでいる機器に設定できるDPIの上限。DPIを切り替えられない機器では0。
    int dpiMax() const;
    /// 編集中のプロファイルのDPIのステージ（低い順）と、有効なステージの位置。
    QVariantList dpiStages() const;
    int dpiStage() const;

    QVariantList profiles() const;
    /// 画面で編集しているプロファイル。フォーカス中のウィンドウが変わっても変わらない。
    QString editProfileId() const;
    QString editProfileName() const;
    QStringList editProfileRules() const;
    bool editProfileIsDefault() const;
    /// リマップが今使っているプロファイル。自動切替がオンならフォーカス中のアプリで決まる。
    QString inUseProfileId() const;

    QVariantList controls() const;
    QString selectedControlId() const { return m_selectedControlId; }
    QVariantMap selectedControl() const;
    QString activeControlId() const { return m_activeControlId; }

    QVariantList keyOptions() const;
    /// 図と編集欄がHypershiftレイヤーを扱っているか。
    bool hypershiftLayer() const { return m_hypershiftLayer; }
    /// 編集中のプロファイルに、いま図に出ている入力の中でHypershiftのボタンがあるか。
    bool hasHypershiftButton() const;

    QString activeWindowClass() const { return m_hyprland.windowClass(); }
    bool hyprlandConnected() const { return m_hyprland.connected(); }
    /// 開いているアプリ。最近使った順で、各要素はappClassとtitleを持つ。refreshOpenApps()で取り直す。
    QVariantList openApps() const { return m_openApps; }

    bool remapperRunning() const;
    bool permissionOk() const;
    QString statusMessage() const;
    /// 権限の不足や機器の判定失敗など、ユーザーの対処が要る問題。問題がなければ空。
    QStringList problems() const;
    int remappedCount() const;

    Q_INVOKABLE void selectDevice(const QString &deviceId);
    Q_INVOKABLE void selectDeviceByIndex(int index);
    Q_INVOKABLE void setDeviceEnabled(bool enabled);
    Q_INVOKABLE void setSidePlate(const QString &plate);
    Q_INVOKABLE void setStickMode(const QString &mode);
    Q_INVOKABLE void cycleStickMode();
    /// 4方向で斜めの同時入力を受け付ける幅を度で指定する。
    Q_INVOKABLE void setDiagonalWidth(int degrees);
    Q_INVOKABLE void setAnalogStick(const QString &stick);
    /// 編集中のプロファイルで、スティックの向きを回転後にするかどうかを決める。
    Q_INVOKABLE void setStickRotated(bool rotated);
    Q_INVOKABLE void setAutoSwitch(bool enabled);
    /// 編集中のプロファイルにDPIのステージを足す。範囲外、重複、上限の個数を超える場合は足さずにfalseを返す。
    Q_INVOKABLE bool addDpiStage(int dpi);
    /// ステージを消す。最後の1つは消さない。
    Q_INVOKABLE void removeDpiStage(int index);
    /// 有効なステージを選ぶ。
    Q_INVOKABLE void selectDpiStage(int index);

    /// 編集するプロファイルを選ぶ。使用中のプロファイルは変えない。
    Q_INVOKABLE void selectProfile(const QString &profileId);
    /// 自動切替がオフのときに使うプロファイルを選ぶ。
    Q_INVOKABLE void useProfile(const QString &profileId);
    Q_INVOKABLE QString addProfile(const QString &name, const QString &appRule = {});
    /// 開いているアプリをHyprlandに問い合わせる。結果はopenAppsに入る。
    Q_INVOKABLE void refreshOpenApps();
    Q_INVOKABLE void renameProfile(const QString &profileId, const QString &newName);
    /// 連動するアプリ（ウィンドウクラスのパターン）を足す。
    Q_INVOKABLE void addProfileRule(const QString &profileId, const QString &rule);
    Q_INVOKABLE void removeProfileRule(const QString &profileId, const QString &rule);
    Q_INVOKABLE bool deleteProfile(const QString &profileId);

    Q_INVOKABLE void selectControl(const QString &controlId);
    /// 図と編集欄で扱うレイヤーを選ぶ。trueならHypershiftレイヤー、falseなら標準レイヤー。
    Q_INVOKABLE void setHypershiftLayer(bool hypershift);
    Q_INVOKABLE void setBindingDefault();
    Q_INVOKABLE void setBindingDisabled();
    Q_INVOKABLE void setBindingKeyCombo(const QStringList &modifiers, const QString &keyToken);
    Q_INVOKABLE bool captureQtKey(int qtKey, int qtModifiers);
    Q_INVOKABLE void resetProfileBindings();

    /// DPIを切り替える入力（kCodeDpi…）が押されたときに、その機器で使用中のプロファイルの有効なステージを変える。
    void handleDpiAction(const QString &deviceId, uint32_t action);
    /// ステージを持たないプロファイルに、機器が持っていたステージを取り込む。activeはstagesの中の位置。
    void importDpiStages(const QString &deviceId, const QString &profileId, const QList<int> &stages, int active);

    /// リマップを始めるか止める。画面では、デーモンに頼む。デーモンがいなければ起動する。
    Q_INVOKABLE void toggleRemapper();
    bool startRemapper();
    /// デーモンとして、画面からの接続を待ち受ける。socketPathが空なら既定の場所。
    bool serveDaemon(const QString &socketPath = {}, QString *error = nullptr);
    /// 機器とリマップの今の状態。画面では、デーモンから最後に受け取ったもの。
    omapse::RuntimeState runtimeState() const;
    /// ウィンドウが前面にある間だけ、Dockのマウスの応答を確かめ続ける。
    Q_INVOKABLE void setWindowActive(bool active);
    /// Dockへの問い合わせが終わるまで待つ。すぐ結果を出して終わるCLI用。
    void waitForDevices();
    void refreshTranslations();

    // CLIのJSON出力とテスト用。
    QJsonObject statusJson() const;
    QJsonObject devicesJson() const;
    const omapse::AppConfig &config() const { return m_config; }

signals:
    void stateChanged();
    void windowChanged();
    void openAppsChanged();
    void engineChanged();
    void activityChanged();
    /// 機器の入力が押されたか離された。
    void controlActivity(const QString &deviceId, const QString &controlId, bool pressed);

private:
    void stopRemapper();
    void launchDaemon();
    void noteActivity(const QString &deviceId, const QString &controlId, bool pressed);
    void reloadConfig();
    QString effectiveProfile(const QString &deviceId) const;
    void applyWindowSwitch(const QString &windowClass);
    void persist();
    void ensureValidSelection();
    QString hypershiftFallbackText(const omapse::Profile *profile, const omapse::ControlSpec &ctrl) const;
    QMap<QString, omapse::BindingAction> *editBindings(const omapse::ControlSpec **control = nullptr);
    void pushRunnerConfig();
    QString connectionState(const QString &deviceId) const;

    QString m_configPath;
    Mode m_mode = Mode::Client;
    omapse::AppConfig m_config;
    HyprlandWatcher m_hyprland;
    omapse::EvdevRunner m_runner;
    omapse::DaemonClient *m_client = nullptr; // 画面だけが持つ
    omapse::DaemonServer *m_server = nullptr; // デーモンだけが持つ
    omapse::RuntimeState m_remote;            // デーモンから最後に受け取った状態
    QFileSystemWatcher m_configWatcher;
    QTimer m_configDebounce;

    QString m_selectedDeviceId = "tartarus-v2-pro";
    QString m_selectedControlId;
    bool m_hypershiftLayer = false;
    QString m_activeControlId;
    QMap<QString, QString> m_effectiveProfiles; // deviceId -> 使用中のプロファイル
    QMap<QString, QString> m_editProfiles;      // deviceId -> 編集中のプロファイル
    QVariantList m_openApps;
    omapse::KeyboardLayout m_keyboardLayout;
    omapse::KeyLabels m_keyLabels{m_keyboardLayout};
    QString m_configReadError;
    QString m_configSaveError;
    QString m_daemonError;
    bool m_windowActive = false;
    bool m_pickedConnectedDevice = false;
    QTimer m_activityClear;
};
