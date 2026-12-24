#pragma once

#include "config.h"
#include "devicemode.h"
#include "devices.h"
#include "dockprobe.h"

#include <QFileSystemWatcher>
#include <QHash>
#include <QList>
#include <QMap>
#include <QObject>
#include <QSocketNotifier>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <atomic>
#include <mutex>
#include <thread>

namespace razermap {

/// 機器がPCにつながっている経路。値が小さいほど、状態の表示で優先する。
enum class DeviceLink {
    Wired,    ///< ケーブルで直結
    Receiver, ///< 専用の無線レシーバー。本体の電源が入っているかは分からない
    Dock,     ///< Mouse Dock Pro経由
};

struct DetectedDevice {
    QString deviceId;
    QString hardwareName;
    uint16_t vendorId = 0;
    uint16_t productId = 0;
    QStringList eventPaths; // 例: /dev/input/event14、/dev/input/event15
    QStringList unreadablePaths;
    QMap<int, QString> hidrawPaths; // USBインターフェースの番号 -> hidraw。Dock経由ならDockのもの
    QString stickPath;              // スティックが軸として届くゲームパッドのノード。なければ空
    DeviceLink link = DeviceLink::Wired;
    bool mouseAvailable = true; // Dock経由のとき、本体がDockに応答しているか

    bool readable() const { return unreadablePaths.isEmpty(); }
};

/// Mouse Dock Pro。入力ノードはDockの製品番号で出るので、どの機種の入力かは問い合わせて決める。
struct DetectedDock {
    QStringList eventPaths;
    QStringList unreadablePaths;
    QMap<int, QString> hidrawPaths; // USBインターフェースの番号 -> hidraw
    QString hidrawPath;             // 問い合わせを受けるインターフェース0のhidraw。見つからなければ空

    bool present() const { return !eventPaths.isEmpty(); }
};

struct ScanResult {
    QMap<QString, DetectedDevice> devices; // 自分の製品番号で見えている機器
    DetectedDock dock;
};

enum class DockStatus {
    Absent,      ///< Dockがない
    Pending,     ///< 問い合わせの応答待ち
    Identified,  ///< 対応機種が登録されている
    Empty,       ///< マウスが登録されていない
    Unsupported, ///< 登録されているのは対応外の機種
    Failed,      ///< 問い合わせに失敗した
};

struct PermissionStatus {
    bool uinputWritable = false;
    QStringList unreadableDeviceIds;
};

// 機器の検出、権限の確認、そして機器の入力 -> RemapEngine -> uinputと流すリマップ用のスレッドを受け持つ。
// リマップ中は機器をドライバーモードにする。このモードの機器は、本体メモリの割り当てに関係なく
// 決まった入力を送るので、変換の結果がRazermapのプロファイルだけで決まる。
// マウスのDPIのステージは、使用中のプロファイルのものを機器に書き、止めるときに元へ戻す。
class EvdevRunner : public QObject {
    Q_OBJECT

public:
    explicit EvdevRunner(QObject *parent = nullptr, bool enableHardware = true);
    ~EvdevRunner() override;

    QMap<QString, DetectedDevice> detectedDevices() const { return m_detected; }
    PermissionStatus permissionStatus() const { return m_permissions; }
    DockStatus dockStatus() const { return m_dockStatus; }
    QString dockError() const { return m_dock.error; }
    uint16_t unsupportedDockProductId() const;
    /// 機器に付いているサイドパネル。"2"・"6"・"12"、付いていなければ"none"、分からなければ空。
    /// リマップは、画面で選んでいるプレートではなく、このプレートの割り当てを使う。
    QString attachedSidePlate(const QString &deviceId) const;
    /// 機器への問い合わせの応答を待っている間はtrue。終わるとdevicesChangedが出る。
    bool querying() const { return m_dockStatus == DockStatus::Pending || m_panelQueries > 0; }
    bool running() const { return m_running.load(); }
    QString lastError() const { return m_lastError; }

    void rescan();
    /// Dockのマウスが応答しているかを定期的に確かめるかどうか。画面に状態を出している間だけ有効にする。
    void setPresencePolling(bool enabled);
    bool start(const AppConfig &config, const QMap<QString, QString> &activeProfiles);
    void stop();
    void updateConfig(const AppConfig &config, const QMap<QString, QString> &activeProfiles);

    static ScanResult scanSysfs(const QString &sysInputRoot = "/sys/class/input",
                                const QString &devInputRoot = "/dev/input",
                                const QString &sysHidrawRoot = "/sys/class/hidraw", const QString &devRoot = "/dev");
    /// Dockの入力を割り当てる登録枠を選ぶ。対応機種のうち応答中の枠を優先し、対応機種がなければnullptr。
    static const DockSlot *chooseDockSlot(const QList<DockSlot> &paired);
    /// Dockの入力ノードを、その枠のマウスの入力として機器一覧に加える。
    static QMap<QString, DetectedDevice> withDockedMouse(const ScanResult &scan, const DockSlot &slot);

signals:
    void devicesChanged();
    void runningChanged();
    void errorChanged(const QString &message);
    void controlActivity(const QString &deviceId, const QString &controlId, bool pressed);
    /// DPIを切り替える入力が押された。actionはkCodeDpi…。切り替え先は、受け取った側がプロファイルに書いて決める。
    void dpiActionRequested(const QString &deviceId, uint32_t action);
    /// DPIのステージを持たないプロファイルを使い始めたので、機器が持っていたステージを知らせる。
    void dpiStagesRead(const QString &deviceId, const QString &profileId, const QList<int> &stages, int active);

private:
    /// リマップ用のスレッドが読む入力の経路。
    enum class SourceKind {
        Evdev,        ///< キーボードやマウスの入力ノード。つかんで横取りする
        Stick,        ///< スティックの軸が届くゲームパッドのノード。つかんで横取りする
        VendorReport, ///< 通知が届くhidraw。読むだけ
        RawMouse,     ///< マウス用の生のレポートが届くhidraw。読むだけ
    };
    struct SourceTarget {
        QString path;
        QString deviceId;
        SourceKind kind = SourceKind::Evdev;
        bool operator==(const SourceTarget &other) const {
            return path == other.path && deviceId == other.deviceId && kind == other.kind;
        }
    };
    /// ドライバーモードにする機器と、機器に書くスティックとDPIの設定。
    struct ControlTarget {
        QString deviceId;
        QString configPath;
        bool hasStick = false;
        bool stickRight = false;
        bool stickRotated = false;
        int dpiMax = 0;       ///< 0ならDPIを書かない
        QString profileId;    ///< DPIのステージを持つプロファイル
        QList<int> dpiStages; ///< 空なら、機器が持っていたステージを使う
        int dpiStage = 0;
        /// DPI以外の設定が同じかどうか。
        bool sameSetup(const ControlTarget &other) const {
            return deviceId == other.deviceId && configPath == other.configPath && hasStick == other.hasStick
                   && stickRight == other.stickRight && stickRotated == other.stickRotated;
        }
        bool operator==(const ControlTarget &other) const {
            return sameSetup(other) && dpiMax == other.dpiMax && profileId == other.profileId
                   && dpiStages == other.dpiStages && dpiStage == other.dpiStage;
        }
    };

    void workerLoop();
    void wakeWorker();
    void queryDock();
    void applyDockResult(const DockQueryResult &result);
    void refreshDetected();
    void updateTargets();
    void watchPanels();
    void queryPanel(const QString &deviceId, const QString &configPath);
    void setAttachedPlate(const QString &deviceId, const QString &plate);

    bool m_enableHardware = true;
    QFileSystemWatcher m_devWatcher;
    QTimer m_rescanDebounce;

    ScanResult m_scan;
    DockQueryResult m_dock;
    bool m_dockAnswered = false;
    bool m_dockQueryRunning = false;
    DockStatus m_dockStatus = DockStatus::Absent;
    QTimer m_dockPoll;

    QMap<QString, DetectedDevice> m_detected;
    // リマップしていない間、サイドパネルの付け替えの通知を読む口。
    struct PanelWatch {
        int fd = -1;
        QSocketNotifier *notifier = nullptr;
    };
    QList<PanelWatch> m_panelWatches;
    int m_panelQueries = 0;
    PermissionStatus m_permissions;
    QString m_lastError;

    std::atomic<bool> m_running{false};
    std::atomic<bool> m_stopRequested{false};
    std::atomic<bool> m_configDirty{false};
    std::atomic<bool> m_targetsDirty{false};
    int m_wakeFd = -1;

    mutable std::mutex m_mutex;
    AppConfig m_config;
    QMap<QString, QString> m_activeProfiles;
    QMap<QString, QString> m_attachedPlates; // deviceId -> 付いているサイドパネル。m_mutexで守る
    QList<SourceTarget> m_sources;   // ワーカーが読む入力の経路。m_mutexで守る
    QList<ControlTarget> m_controls; // ワーカーがドライバーモードにする機器。m_mutexで守る
    std::thread m_thread;
};

} // namespace razermap
