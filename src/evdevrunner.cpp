#include "evdevrunner.h"

#include "devicemode.h"
#include "remapengine.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMetaObject>
#include <QSet>
#include <QtConcurrent>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace omapse {

namespace {

QString readTrimmed(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}

// ビット1 = EV_KEY、ビット2 = EV_REL、ビット3 = EV_ABS。
// ゲームパッドやジョイスティックだけのノード（EV_ABSがあってEV_RELがない）は除く。
// Tartarusが持つ仮想Xboxパッドのインターフェースを横取りしないため。
bool isKeyboardOrMouseNode(const QString &evHex) {
    bool okEv = false;
    const unsigned long long evBits = evHex.toULongLong(&okEv, 16);
    if (!okEv)
        return false;
    const bool hasKey = (evBits & (1ULL << EV_KEY)) != 0;
    const bool hasRel = (evBits & (1ULL << EV_REL)) != 0;
    const bool hasAbs = (evBits & (1ULL << EV_ABS)) != 0;
    if (!hasKey)
        return false;
    if (hasAbs && !hasRel)
        return false;
    return true;
}

// キーやボタンと軸だけを持ち、相対移動を持たないノード。
bool isGamepadNode(const QString &evHex) {
    bool ok = false;
    const unsigned long long evBits = evHex.toULongLong(&ok, 16);
    return ok && (evBits & (1ULL << EV_KEY)) && (evBits & (1ULL << EV_ABS)) && !(evBits & (1ULL << EV_REL));
}

// その経路に、押したままのキーやボタンがあるか。
bool hasHeldKey(int fd) {
    unsigned char keys[KEY_MAX / 8 + 1] = {};
    if (::ioctl(fd, EVIOCGKEY(sizeof(keys)), keys) < 0)
        return false;
    return std::any_of(std::begin(keys), std::end(keys), [](unsigned char bits) { return bits != 0; });
}

// 仮想デバイスを1つ作る。productは、同じ名前を持たない2つを見分けるための番号。
int createVirtualUinput(const char *name, uint16_t product, QString *error) {
    const int fd = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) {
        if (error)
            *error = QString("Cannot open /dev/uinput: %1").arg(QString::fromLocal8Bit(std::strerror(errno)));
        return -1;
    }

    auto enableBit = [&](unsigned long req, int bit) { ::ioctl(fd, req, bit); };
    enableBit(UI_SET_EVBIT, EV_KEY);
    enableBit(UI_SET_EVBIT, EV_REL);
    enableBit(UI_SET_EVBIT, EV_SYN);

    // 標準のキーボードのキーとマウスのボタンを有効にする。
    for (int key = 1; key < 248; ++key)
        enableBit(UI_SET_KEYBIT, key);
    for (int btn : {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE, BTN_SIDE, BTN_EXTRA, BTN_FORWARD, BTN_BACK, BTN_TASK})
        enableBit(UI_SET_KEYBIT, btn);

    // ポインタとスクロールホイールの軸を有効にする。
    for (int rel : {REL_X, REL_Y, REL_WHEEL, REL_HWHEEL, REL_WHEEL_HI_RES, REL_HWHEEL_HI_RES})
        enableBit(UI_SET_RELBIT, rel);

    struct uinput_setup usetup{};
    std::snprintf(usetup.name, UINPUT_MAX_NAME_SIZE, "%s", name);
    usetup.id.bustype = BUS_VIRTUAL;
    usetup.id.vendor = 0x1532;
    usetup.id.product = product;
    usetup.id.version = 1;

    if (::ioctl(fd, UI_DEV_SETUP, &usetup) < 0 || ::ioctl(fd, UI_DEV_CREATE) < 0) {
        if (error)
            *error = QString("Failed to initialize uinput device: %1").arg(QString::fromLocal8Bit(std::strerror(errno)));
        ::close(fd);
        return -1;
    }
    return fd;
}

// 通知が届くhidrawのレポート。先頭がレポート番号。
constexpr uint8_t kButtonReportId = 0x04; // 押しているボタンの番号の一覧
constexpr uint8_t kLinkReportId = 0x05;   // 無線の接続状態などの知らせ
constexpr uint8_t kLinkEvent = 0x09;
constexpr uint8_t kLinkConnected = 0x03;
constexpr uint8_t kPanelEvent = 0x0e; // サイドパネルの付け替え。次のバイトが種類
// マウス用の生のレポートの先頭バイトにあるチルトのビット。
constexpr uint8_t kRawTiltLeftBit = 0x20;
constexpr uint8_t kRawTiltRightBit = 0x40;

bool isReadable(const QString &path) {
    return ::access(path.toLocal8Bit().constData(), R_OK) == 0;
}

bool isReadableAndWritable(const QString &path) {
    return ::access(path.toLocal8Bit().constData(), R_OK | W_OK) == 0;
}

// Razerのhidrawを、製品番号とUSBインターフェースの番号ごとに集める。
QMap<uint16_t, QMap<int, QString>> collectHidraws(const QString &sysHidrawRoot, const QString &devRoot) {
    QMap<uint16_t, QMap<int, QString>> result;
    const QStringList entries = QDir(sysHidrawRoot).entryList({"hidraw*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &entry : entries) {
        const QString hidDevice = sysHidrawRoot + "/" + entry + "/device";
        // ueventのHID_IDは「バス:ベンダー:製品」を16進数で持つ。
        QStringList id;
        for (const QString &line : readTrimmed(hidDevice + "/uevent").split('\n')) {
            if (line.startsWith("HID_ID="))
                id = line.mid(7).split(':');
        }
        if (id.size() != 3 || id[1].toUInt(nullptr, 16) != kRazerVendorId)
            continue;
        // HID機器の親がUSBインターフェースで、番号はそこにある。
        const QString usbInterface = QFileInfo(QFileInfo(hidDevice).canonicalFilePath()).path();
        bool ok = false;
        const int number = readTrimmed(usbInterface + "/bInterfaceNumber").toInt(&ok, 16);
        if (ok)
            result[static_cast<uint16_t>(id[2].toUInt(nullptr, 16))].insert(number, devRoot + "/" + entry);
    }
    return result;
}

// 機器の定義が使うhidrawのうち、読み書きできないもの。
QStringList unusableHidraws(const DeviceSpec &spec, const QMap<int, QString> &hidraws) {
    QStringList result;
    for (int number : {spec.configInterface, spec.reportInterface, spec.rawMouseInterface}) {
        const QString path = hidraws.value(number);
        if (!path.isEmpty() && !isReadableAndWritable(path) && !result.contains(path))
            result.append(path);
    }
    return result;
}

// その機器でいま使うプロファイル。指定のプロファイルがなければ既定のもの、それもなければ空のプロファイル。
Profile activeProfileOf(const DeviceConfig &device, const QString &activeProfileId) {
    if (const Profile *profile = device.findProfile(activeProfileId.isEmpty() ? device.activeProfileId : activeProfileId))
        return *profile;
    if (const Profile *profile = device.defaultProfile())
        return *profile;
    return {};
}

void writeUinputEvents(int fd, const QList<OutputEvent> &events) {
    for (const auto &ev : events) {
        struct input_event ie{};
        ie.type = ev.type;
        ie.code = ev.code;
        ie.value = ev.value;
        [[maybe_unused]] const ssize_t written = ::write(fd, &ie, sizeof(ie));
    }
}

} // namespace

EvdevRunner::EvdevRunner(QObject *parent, bool enableHardware)
    : QObject(parent), m_enableHardware(enableHardware) {
    m_rescanDebounce.setSingleShot(true);
    m_rescanDebounce.setInterval(250);
    connect(&m_rescanDebounce, &QTimer::timeout, this, &EvdevRunner::rescan);
    connect(&m_devWatcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_rescanDebounce.start(); });

    // Dockはマウスの接続や切断を知らせてこないので、状態を出している間だけ尋ね直す。
    m_dockPoll.setInterval(3000);
    connect(&m_dockPoll, &QTimer::timeout, this, &EvdevRunner::queryDock);

    if (m_enableHardware) {
        if (QDir("/dev/input").exists())
            m_devWatcher.addPath("/dev/input");
        rescan();
    }
}

EvdevRunner::~EvdevRunner() {
    stop();
    for (const PanelWatch &watch : std::as_const(m_panelWatches))
        ::close(watch.fd);
}

QString EvdevRunner::attachedSidePlate(const QString &deviceId) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_attachedPlates.value(deviceId);
}

void EvdevRunner::setAttachedPlate(const QString &deviceId, const QString &plate) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_attachedPlates.value(deviceId) == plate)
            return;
        if (plate.isEmpty())
            m_attachedPlates.remove(deviceId);
        else
            m_attachedPlates.insert(deviceId, plate);
    }
    // リマップ中なら、変換に使うプレートを切り替えさせる。
    m_configDirty.store(true);
    wakeWorker();
    emit devicesChanged();
}

void EvdevRunner::queryPanel(const QString &deviceId, const QString &configPath) {
    // 応答待ちで止まるので、別スレッドで尋ねる。
    ++m_panelQueries;
    auto *watcher = new QFutureWatcher<RazerReply>(this);
    connect(watcher, &QFutureWatcher<RazerReply>::finished, this, [this, watcher, deviceId] {
        --m_panelQueries;
        const RazerReply reply = watcher->result();
        watcher->deleteLater();
        // 眠っている本体は応答しない。そのときは、前に分かった値を使い続ける。
        const QString previous = attachedSidePlate(deviceId);
        const QString plate = reply.error.isEmpty() && !reply.arguments.isEmpty()
                                  ? sidePlateFromPanelType(static_cast<uint8_t>(reply.arguments[0]))
                                  : previous;
        if (plate != previous)
            setAttachedPlate(deviceId, plate);
        else
            emit devicesChanged();
    });
    watcher->setFuture(QtConcurrent::run([configPath] { return RazerHid(configPath).send(sidePanelQuery()); }));
}

void EvdevRunner::watchPanels() {
    for (const PanelWatch &watch : std::as_const(m_panelWatches)) {
        delete watch.notifier;
        ::close(watch.fd);
    }
    m_panelWatches.clear();
    // リマップ中は、リマップ用のスレッドが同じ通知を読んで知らせる。
    if (!m_enableHardware || m_running.load())
        return;

    for (const auto &dev : std::as_const(m_detected)) {
        const DeviceSpec *spec = findDeviceSpec(dev.deviceId);
        const QString configPath = dev.hidrawPaths.value(spec->configInterface);
        if (spec->sidePlates.isEmpty() || configPath.isEmpty() || dev.unreadablePaths.contains(configPath))
            continue;

        const QString reportPath = dev.hidrawPaths.value(spec->reportInterface);
        const int fd = reportPath.isEmpty() || dev.unreadablePaths.contains(reportPath)
                           ? -1
                           : ::open(reportPath.toLocal8Bit().constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) {
            auto *notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
            connect(notifier, &QSocketNotifier::activated, this, [this, fd, notifier, deviceId = dev.deviceId, configPath] {
                uint8_t report[64];
                ssize_t size = 0;
                while ((size = ::read(fd, report, sizeof(report))) > 0) {
                    if (size < 3 || report[0] != kLinkReportId)
                        continue;
                    if (report[1] == kPanelEvent)
                        setAttachedPlate(deviceId, sidePlateFromPanelType(report[2]));
                    else if (report[1] == kLinkEvent && report[2] == kLinkConnected)
                        queryPanel(deviceId, configPath);
                }
                // 抜かれた機器は読めなくなる。次の走査で作り直すまで止める。
                if (size < 0 && errno != EAGAIN)
                    notifier->setEnabled(false);
            });
            m_panelWatches.append({fd, notifier});
        }
        queryPanel(dev.deviceId, configPath);
    }
}

ScanResult EvdevRunner::scanSysfs(const QString &sysInputRoot, const QString &devInputRoot,
                                  const QString &sysHidrawRoot, const QString &devRoot) {
    ScanResult result;
    QDir dir(sysInputRoot);
    const QStringList entries = dir.entryList({"event*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &entry : entries) {
        const QString devDir = sysInputRoot + "/" + entry + "/device";
        bool okVid = false, okPid = false;
        const uint16_t vid = readTrimmed(devDir + "/id/vendor").toUShort(&okVid, 16);
        const uint16_t pid = readTrimmed(devDir + "/id/product").toUShort(&okPid, 16);
        if (!okVid || !okPid)
            continue;
        const bool isDock = vid == kRazerVendorId && pid == kMouseDockProProductId;
        const QString name = readTrimmed(devDir + "/name");
        const DeviceSpec *spec = isDock ? nullptr : matchHardwareDevice(vid, pid, name);
        if (!spec && !isDock)
            continue;

        const QString devPath = devInputRoot + "/" + entry;
        const QString evHex = readTrimmed(devDir + "/capabilities/ev");
        if (!isKeyboardOrMouseNode(evHex)) {
            // スティックを持つ機器のゲームパッドのノードは、軸を読むために覚えておく。
            if (spec && !spec->stickModes.isEmpty() && isGamepadNode(evHex) && isReadable(devPath))
                result.devices[spec->id].stickPath = devPath;
            continue;
        }

        if (isDock) {
            result.dock.eventPaths.append(devPath);
            if (!isReadable(devPath))
                result.dock.unreadablePaths.append(devPath);
            continue;
        }

        auto &rec = result.devices[spec->id];
        const DeviceLink link = spec->receiverProductIds.contains(pid) ? DeviceLink::Receiver : DeviceLink::Wired;
        if (rec.eventPaths.isEmpty() || link < rec.link) {
            rec.link = link;
            rec.hardwareName = name;
            rec.vendorId = vid;
            rec.productId = pid;
        }
        rec.deviceId = spec->id;
        rec.eventPaths.append(devPath);
        if (!isReadable(devPath))
            rec.unreadablePaths.append(devPath);
    }

    const auto hidraws = collectHidraws(sysHidrawRoot, devRoot);
    for (auto it = result.devices.begin(); it != result.devices.end();) {
        // 入力ノードがなく、ゲームパッドのノードだけが見えた機器は、つながっていないものとして扱う。
        if (it->eventPaths.isEmpty()) {
            it = result.devices.erase(it);
            continue;
        }
        it->hidrawPaths = hidraws.value(it->productId);
        it->unreadablePaths += unusableHidraws(*findDeviceSpec(it->deviceId), it->hidrawPaths);
        ++it;
    }
    if (result.dock.present()) {
        result.dock.hidrawPaths = hidraws.value(kMouseDockProProductId);
        result.dock.hidrawPath = result.dock.hidrawPaths.value(0);
    }
    return result;
}

const DockSlot *EvdevRunner::chooseDockSlot(const QList<DockSlot> &paired) {
    const DockSlot *chosen = nullptr;
    for (const DockSlot &slot : paired) {
        if (!matchHardwareDevice(kRazerVendorId, slot.productId, {}))
            continue;
        if (slot.available)
            return &slot;
        if (!chosen)
            chosen = &slot;
    }
    return chosen;
}

QMap<QString, DetectedDevice> EvdevRunner::withDockedMouse(const ScanResult &scan, const DockSlot &slot) {
    QMap<QString, DetectedDevice> devices = scan.devices;
    const DeviceSpec *spec = matchHardwareDevice(kRazerVendorId, slot.productId, {});
    if (!spec || !scan.dock.present())
        return devices;

    auto &rec = devices[spec->id];
    if (rec.eventPaths.isEmpty()) {
        rec.deviceId = spec->id;
        rec.hardwareName = "Razer Mouse Dock Pro";
        rec.vendorId = kRazerVendorId;
        rec.productId = slot.productId;
        rec.link = DeviceLink::Dock;
        rec.mouseAvailable = slot.available;
    }
    rec.eventPaths += scan.dock.eventPaths;
    rec.unreadablePaths += scan.dock.unreadablePaths;
    // Dock経由のマウスとは、Dockのhidrawでやり取りする。
    if (rec.link == DeviceLink::Dock) {
        rec.hidrawPaths = scan.dock.hidrawPaths;
        rec.unreadablePaths += unusableHidraws(*spec, rec.hidrawPaths);
    }
    return devices;
}

uint16_t EvdevRunner::unsupportedDockProductId() const {
    return m_dockStatus == DockStatus::Unsupported && !m_dock.paired.isEmpty() ? m_dock.paired.first().productId : 0;
}

void EvdevRunner::rescan() {
    if (!m_enableHardware)
        return;

    const QString previousHidraw = m_scan.dock.hidrawPath;
    m_scan = scanSysfs();
    // Dockが抜かれたか挿し直されたら、前の応答は使わない。
    if (!m_scan.dock.present() || m_scan.dock.hidrawPath != previousHidraw) {
        m_dockAnswered = false;
        m_dock = {};
    }
    refreshDetected();
    queryDock();
}

void EvdevRunner::setPresencePolling(bool enabled) {
    if (!m_enableHardware)
        return;
    if (enabled) {
        queryDock();
        m_dockPoll.start();
    } else {
        m_dockPoll.stop();
    }
}

void EvdevRunner::queryDock() {
    if (m_dockQueryRunning || !m_scan.dock.present())
        return;
    if (m_scan.dock.hidrawPath.isEmpty()) {
        applyDockResult({{}, "control interface not found"});
        return;
    }

    // 応答待ちで止まるので、別スレッドで尋ねる。
    m_dockQueryRunning = true;
    auto *watcher = new QFutureWatcher<DockQueryResult>(this);
    connect(watcher, &QFutureWatcher<DockQueryResult>::finished, this, [this, watcher] {
        m_dockQueryRunning = false;
        applyDockResult(watcher->result());
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run(queryDockSlots, m_scan.dock.hidrawPath));
}

void EvdevRunner::applyDockResult(const DockQueryResult &result) {
    if (!m_scan.dock.present())
        return;
    const bool hadAnswer = m_dockAnswered && m_dock.error.isEmpty();
    if (hadAnswer && !result.error.isEmpty()) {
        // 一度の失敗でマウスを見失わないよう、前の応答を使い続ける。
        qWarning("omapse: Mouse Dock Pro query failed: %s", qPrintable(result.error));
        return;
    }
    if (m_dockAnswered && m_dock == result)
        return;
    m_dockAnswered = true;
    m_dock = result;
    refreshDetected();
}

void EvdevRunner::refreshDetected() {
    m_detected = m_scan.devices;
    if (!m_scan.dock.present()) {
        m_dockStatus = DockStatus::Absent;
    } else if (!m_dockAnswered) {
        m_dockStatus = DockStatus::Pending;
    } else if (!m_dock.error.isEmpty()) {
        m_dockStatus = DockStatus::Failed;
    } else if (m_dock.paired.isEmpty()) {
        m_dockStatus = DockStatus::Empty;
    } else if (const DockSlot *slot = chooseDockSlot(m_dock.paired)) {
        m_dockStatus = DockStatus::Identified;
        m_detected = withDockedMouse(m_scan, *slot);
    } else {
        m_dockStatus = DockStatus::Unsupported;
    }

    PermissionStatus perm;
    perm.uinputWritable = (::access("/dev/uinput", W_OK) == 0);
    for (const auto &dev : std::as_const(m_detected)) {
        if (!dev.readable())
            perm.unreadableDeviceIds.append(dev.deviceId);
    }
    m_permissions = perm;

    {
        // つながっていない機器のパネルは分からないものとして扱う。
        std::lock_guard<std::mutex> lock(m_mutex);
        m_attachedPlates.removeIf([this](const std::pair<const QString &, QString &> &entry) {
            return !m_detected.contains(entry.first);
        });
    }
    updateTargets();
    watchPanels();
    emit devicesChanged();
}

void EvdevRunner::updateTargets() {
    QList<SourceTarget> sources;
    QList<ControlTarget> controls;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (const auto &dev : std::as_const(m_detected)) {
            // 設定にない機器は有効として扱う（DeviceConfigの既定値）。
            if (m_config.devices.contains(dev.deviceId) && !m_config.devices.value(dev.deviceId).enabled)
                continue;
            const DeviceSpec *spec = findDeviceSpec(dev.deviceId);
            const Profile profile = activeProfileOf(m_config.devices.value(dev.deviceId), m_activeProfiles.value(dev.deviceId));
            auto usable = [&](const QString &path) { return !path.isEmpty() && !dev.unreadablePaths.contains(path); };

            for (const QString &path : dev.eventPaths) {
                if (usable(path))
                    sources.append({path, dev.deviceId, SourceKind::Evdev});
            }
            // アナログモードでは、スティックを機器自身のゲームパッドに任せる。
            const bool hasStick = !spec->stickModes.isEmpty();
            if (hasStick && usable(dev.stickPath) && profile.stickMode != "analog")
                sources.append({dev.stickPath, dev.deviceId, SourceKind::Stick});
            if (const QString path = dev.hidrawPaths.value(spec->reportInterface); usable(path))
                sources.append({path, dev.deviceId, SourceKind::VendorReport});
            if (const QString path = dev.hidrawPaths.value(spec->rawMouseInterface); usable(path))
                sources.append({path, dev.deviceId, SourceKind::RawMouse});
            if (const QString path = dev.hidrawPaths.value(spec->configInterface); usable(path)) {
                controls.append({dev.deviceId, path, hasStick, profile.analogStick == "right", profile.stickRotated,
                                 spec->dpiMax, profile.id, profile.dpiStages, profile.dpiStage});
            }
        }
        if (sources == m_sources && controls == m_controls)
            return;
        m_sources = sources;
        m_controls = controls;
    }
    m_targetsDirty.store(true);
    wakeWorker();
}

bool EvdevRunner::start(const AppConfig &config, const QMap<QString, QString> &activeProfiles) {
    if (m_running.load()) {
        updateConfig(config, activeProfiles);
        return true;
    }

    if (!m_enableHardware) {
        m_lastError = "Hardware access is disabled";
        emit errorChanged(m_lastError);
        return false;
    }

    rescan();
    // 読めない機器があっても、読める機器だけで始める。uinputがなければ出力先がないので始めない。
    m_lastError.clear();
    if (!m_permissions.uinputWritable) {
        emit errorChanged({});
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_config = config;
        m_activeProfiles = activeProfiles;
    }
    updateTargets();

    m_wakeFd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (m_wakeFd < 0) {
        m_lastError = "Failed to create eventfd";
        emit errorChanged(m_lastError);
        return false;
    }

    m_stopRequested.store(false);
    m_configDirty.store(false);
    m_targetsDirty.store(true);
    m_running.store(true);
    m_lastError.clear();
    emit errorChanged({});
    emit runningChanged();
    watchPanels();

    m_thread = std::thread(&EvdevRunner::workerLoop, this);
    return true;
}

void EvdevRunner::stop() {
    if (!m_running.load() && !m_thread.joinable())
        return;

    m_stopRequested.store(true);
    wakeWorker();
    if (m_thread.joinable())
        m_thread.join();
    if (m_wakeFd >= 0) {
        ::close(m_wakeFd);
        m_wakeFd = -1;
    }
    if (m_running.exchange(false))
        emit runningChanged();
    watchPanels();
}

void EvdevRunner::updateConfig(const AppConfig &config, const QMap<QString, QString> &activeProfiles) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_config = config;
        m_activeProfiles = activeProfiles;
    }
    m_configDirty.store(true);
    wakeWorker();
    updateTargets();
}

void EvdevRunner::wakeWorker() {
    if (m_wakeFd >= 0) {
        const uint64_t one = 1;
        [[maybe_unused]] const ssize_t res = ::write(m_wakeFd, &one, sizeof(one));
    }
}

void EvdevRunner::workerLoop() {
    // キーボードの出力は、ほかの機器の出力とは別の仮想デバイスへ出す。コンポジターがキーボードにだけ掛けている
    // 設定（修飾キーの入れ替えなど）を、キーパッドやマウスが送るキーには掛けずに済ませるため。
    QString err;
    const int inputFd = createVirtualUinput("Omapse Virtual Input", 0x9999, &err);
    const int keyboardFd = inputFd < 0 ? -1 : createVirtualUinput("Omapse Virtual Keyboard", 0x9998, &err);
    if (keyboardFd < 0) {
        if (inputFd >= 0) {
            ::ioctl(inputFd, UI_DEV_DESTROY);
            ::close(inputFd);
        }
        m_running.store(false);
        QMetaObject::invokeMethod(
            this,
            [this, err] {
                m_lastError = err;
                emit errorChanged(err);
                emit runningChanged();
                watchPanels();
            },
            Qt::QueuedConnection);
        return;
    }

    // その機器の出力を書く仮想デバイス。
    auto outputFd = [&](const QString &deviceId) {
        const DeviceSpec *spec = findDeviceSpec(deviceId);
        return spec && spec->kind == "keyboard" ? keyboardFd : inputFd;
    };

    // 開いている入力の経路。
    struct OpenSource {
        int fd = -1;
        SourceTarget target;
        QHash<uint8_t, int> buttonCounts; // 通知に載っている番号ごとの個数
        uint8_t tiltBits = 0;
        QString stickSector;
    };
    // ドライバーモードにする機器の状態。
    struct ControlState {
        ControlTarget target;
        bool applied = false;
        qint64 lastAttemptMs = 0;
        QString lastError;
    };
    // Omapseが書き換える前の、スティックの向きと出力先。機器を挿し直しても、最初に読んだ値を持ち続ける。
    struct SavedStick {
        uint8_t direction = 0;
        uint8_t output = 0;
    };

    // 占有して読む経路かどうか。
    const auto grabs = [](const SourceTarget &target) {
        return target.kind == SourceKind::Evdev || target.kind == SourceKind::Stick;
    };

    QList<OpenSource> sources;
    // キーが離されるのを待っている経路。占有せずに開き、離されたことを知るためだけに見る。
    QList<int> waitingFds;
    QMap<QString, ControlState> controls;
    QMap<QString, SavedStick> savedSticks;
    // Omapseが書き換える前のDPIのステージと、機器に最後に書いたステージ。
    QMap<QString, DpiStages> savedDpi;
    QMap<QString, DpiStages> writtenDpi;
    QMap<QString, RemapEngine> engines;
    QElapsedTimer clock;
    clock.start();

    auto notifyActivity = [this](const QString &deviceId, const QString &controlId, bool pressed) {
        QMetaObject::invokeMethod(
            this, [this, deviceId, controlId, pressed] { emit controlActivity(deviceId, controlId, pressed); },
            Qt::QueuedConnection);
    };

    auto syncEngines = [&] {
        AppConfig cfg;
        QMap<QString, QString> active;
        QMap<QString, QString> plates;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            cfg = m_config;
            active = m_activeProfiles;
            plates = m_attachedPlates;
        }
        for (const auto &spec : supportedDevices()) {
            // 押している入力の記録を保つため、機器の定義を渡すのは最初の1回だけにする。
            if (!engines.contains(spec.id))
                engines[spec.id].setDevice(&spec);
            const DeviceConfig dc = cfg.devices.value(spec.id);
            // 付いているプレートが分かるまでは、画面で選んでいるプレートとして扱う。
            writeUinputEvents(outputFd(spec.id), engines[spec.id].setProfile(activeProfileOf(dc, active.value(spec.id)),
                                                                             plates.value(spec.id, dc.sidePlate)));
        }
    };

    // 機器が知らせてきたサイドパネルを覚え、変換に使うプレートを切り替える。
    auto setPlate = [&](const QString &deviceId, const QString &plate) {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_attachedPlates.value(deviceId) == plate)
                return;
            if (plate.isEmpty())
                m_attachedPlates.remove(deviceId);
            else
                m_attachedPlates.insert(deviceId, plate);
        }
        syncEngines();
        QMetaObject::invokeMethod(this, [this] { emit devicesChanged(); }, Qt::QueuedConnection);
    };

    // 使用中のプロファイルのDPIのステージを機器に書く。機器が同じ内容を持っていれば書かない。失敗したら理由を返す。
    auto applyDpi = [&](const ControlTarget &target, RazerHid &hid) -> QString {
        if (target.dpiMax == 0)
            return {};
        const QString &deviceId = target.deviceId;
        if (!savedDpi.contains(deviceId)) {
            const RazerReply reply = hid.send(dpiStagesQuery());
            if (!reply.error.isEmpty())
                return reply.error;
            const auto stages = parseDpiStages(reply.arguments);
            if (!stages)
                return QStringLiteral("unexpected DPI stage reply");
            savedDpi.insert(deviceId, *stages);
            writtenDpi.insert(deviceId, *stages);
        }

        DpiStages wanted;
        if (target.dpiStages.isEmpty()) {
            // ステージを持たないプロファイルでは、機器が持っていたステージを使い、プロファイルへ取り込ませる。
            wanted = savedDpi.value(deviceId);
            QList<int> stages;
            for (const auto &stage : std::as_const(wanted.stages))
                stages.append(stage.first);
            QMetaObject::invokeMethod(
                this,
                [this, deviceId, profileId = target.profileId, stages, active = wanted.active] {
                    emit dpiStagesRead(deviceId, profileId, stages, active);
                },
                Qt::QueuedConnection);
        } else {
            for (const int dpi : target.dpiStages) {
                const auto value = static_cast<uint16_t>(qBound(kDpiMin, dpi, target.dpiMax));
                wanted.stages.append({value, value});
            }
            wanted.active = qBound(0, target.dpiStage, int(wanted.stages.size()) - 1);
        }
        if (writtenDpi.value(deviceId) == wanted)
            return {};
        const QString error = hid.send(dpiStagesCommand(wanted)).error;
        if (error.isEmpty())
            writtenDpi.insert(deviceId, wanted);
        return error;
    };

    // 機器をドライバーモードにし、スティックとDPIの設定を書く。本体が応答しなければ、次に入力が届いたときにやり直す。
    auto applyControl = [&](ControlState &state) {
        state.lastAttemptMs = clock.elapsed();
        const ControlTarget &target = state.target;
        RazerHid hid(target.configPath);
        QString error = hid.openError();
        if (error.isEmpty())
            error = hid.send(deviceModeCommand(true)).error;
        if (error.isEmpty() && target.hasStick) {
            if (!savedSticks.contains(target.deviceId)) {
                const RazerReply direction = hid.send(stickDirectionQuery());
                const RazerReply output = hid.send(stickOutputQuery());
                if (direction.error.isEmpty() && output.error.isEmpty() && direction.arguments.size() >= 2
                    && output.arguments.size() >= 2) {
                    savedSticks.insert(target.deviceId, {static_cast<uint8_t>(direction.arguments[1]),
                                                         static_cast<uint8_t>(output.arguments[1])});
                }
            }
            error = hid.send(stickDirectionCommand(target.stickRotated)).error;
            if (error.isEmpty())
                error = hid.send(stickOutputCommand(target.stickRight)).error;
        }
        if (error.isEmpty())
            error = applyDpi(target, hid);
        if (error.isEmpty() && !findDeviceSpec(target.deviceId)->sidePlates.isEmpty()) {
            const RazerReply panel = hid.send(sidePanelQuery());
            if (panel.error.isEmpty() && !panel.arguments.isEmpty())
                setPlate(target.deviceId, sidePlateFromPanelType(static_cast<uint8_t>(panel.arguments[0])));
        }
        state.applied = error.isEmpty();
        if (error != state.lastError && !error.isEmpty())
            qWarning("omapse: cannot set up %s: %s", qPrintable(target.deviceId), qPrintable(error));
        state.lastError = error;
        if (!state.applied)
            return;
        // 設定を書く前に届いていた入力は読み捨てる。押している最中に設定を変えると、機器は離したことを
        // 知らせてこないので、通すと押されたままになる。すでに通した分は、ここで離す。
        for (const OpenSource &source : std::as_const(sources)) {
            if (source.target.deviceId != target.deviceId || !grabs(source.target))
                continue;
            struct input_event ie{};
            while (::read(source.fd, &ie, sizeof(ie)) == sizeof(ie)) {
            }
        }
        writeUinputEvents(outputFd(target.deviceId), engines[target.deviceId].releaseAll());
    };

    // 機器を通常モードに戻し、スティックとDPIの設定を書き換える前の値にする。
    auto restoreControl = [&](const ControlState &state) {
        RazerHid hid(state.target.configPath);
        // 抜かれた機器には何も送れない。
        if (!hid.openError().isEmpty())
            return;
        if (const auto saved = savedSticks.constFind(state.target.deviceId); saved != savedSticks.constEnd()) {
            hid.send(stickRestoreCommand(stickDirectionQuery(), saved->direction));
            hid.send(stickRestoreCommand(stickOutputQuery(), saved->output));
        }
        const QString &deviceId = state.target.deviceId;
        if (savedDpi.contains(deviceId) && !(writtenDpi.value(deviceId) == savedDpi.value(deviceId))
            && hid.send(dpiStagesCommand(savedDpi.value(deviceId))).error.isEmpty())
            writtenDpi.insert(deviceId, savedDpi.value(deviceId));
        const QString error = hid.send(deviceModeCommand(false)).error;
        if (!error.isEmpty())
            qWarning("omapse: cannot return %s to normal mode: %s", qPrintable(state.target.deviceId), qPrintable(error));
    };

    // 経路を閉じる。その機器の経路がなくなったら、押したままの出力を離す。
    auto dropSource = [&](qsizetype index) {
        const OpenSource source = sources.takeAt(index);
        if (source.target.kind == SourceKind::Evdev || source.target.kind == SourceKind::Stick)
            ::ioctl(source.fd, EVIOCGRAB, 0);
        ::close(source.fd);
        for (const auto &other : std::as_const(sources)) {
            if (other.target.deviceId == source.target.deviceId)
                return;
        }
        writeUinputEvents(outputFd(source.target.deviceId), engines[source.target.deviceId].releaseAll());
    };

    // 読む経路とドライバーモードの機器を、いまつながっていて有効な機器に合わせる。
    // 抜き差し、有効・無効の切り替え、プロファイルの切り替えで呼ばれる。
    auto syncTargets = [&] {
        QList<SourceTarget> sourceTargets;
        QList<ControlTarget> controlTargets;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            sourceTargets = m_sources;
            controlTargets = m_controls;
        }

        for (qsizetype i = sources.size() - 1; i >= 0; --i) {
            if (!sourceTargets.contains(sources[i].target))
                dropSource(i);
        }
        // 押したままのキーがある機器は、離されるまで占有もドライバーモードも待つ。押している最中に占有すると、
        // 離したことがコンポジターに届かず、そのキーが押され続けていることになる。
        for (const int fd : std::as_const(waitingFds))
            ::close(fd);
        waitingFds.clear();
        QList<OpenSource> opened;
        QSet<QString> held;
        for (const SourceTarget &target : std::as_const(sourceTargets)) {
            bool open = false;
            for (const auto &source : std::as_const(sources))
                open = open || source.target == target;
            if (open)
                continue;
            const int fd = ::open(target.path.toLocal8Bit().constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) {
                qWarning("omapse: cannot open %s: %s", qPrintable(target.path), std::strerror(errno));
                continue;
            }
            opened.append({fd, target, {}, 0, {}});
            if (grabs(target) && hasHeldKey(fd))
                held.insert(target.deviceId);
        }
        for (const OpenSource &source : std::as_const(opened)) {
            if (held.contains(source.target.deviceId)) {
                if (grabs(source.target) && hasHeldKey(source.fd))
                    waitingFds.append(source.fd);
                else
                    ::close(source.fd);
                continue;
            }
            if (grabs(source.target) && ::ioctl(source.fd, EVIOCGRAB, 1) < 0) {
                qWarning("omapse: cannot grab %s: %s", qPrintable(source.target.path), std::strerror(errno));
                ::close(source.fd);
                continue;
            }
            sources.append(source);
        }

        for (auto it = controls.begin(); it != controls.end();) {
            bool wanted = false;
            for (const ControlTarget &target : std::as_const(controlTargets))
                wanted = wanted || (target.deviceId == it->target.deviceId && target.configPath == it->target.configPath);
            if (wanted) {
                ++it;
                continue;
            }
            restoreControl(*it);
            it = controls.erase(it);
        }
        for (const ControlTarget &target : std::as_const(controlTargets)) {
            if (held.contains(target.deviceId))
                continue;
            ControlState &state = controls[target.deviceId];
            if (state.applied && state.target == target)
                continue;
            const bool dpiOnly = state.applied && state.target.sameSetup(target);
            state.target = target;
            if (!dpiOnly) {
                applyControl(state);
                continue;
            }
            // DPIだけが変わったときは、モードを設定し直さず、押している入力もそのままにする。
            RazerHid hid(target.configPath);
            const QString error = hid.openError().isEmpty() ? applyDpi(target, hid) : hid.openError();
            if (!error.isEmpty())
                qWarning("omapse: cannot set the DPI of %s: %s", qPrintable(target.deviceId), qPrintable(error));
        }
    };

    // 入力が届いた機器がまだドライバーモードになっていなければ、間を空けてやり直す。
    // 眠っていた無線マウスは、動かして起こした直後にここを通る。
    constexpr qint64 kRetryIntervalMs = 3000;
    auto retryControl = [&](const QString &deviceId) {
        auto it = controls.find(deviceId);
        if (it != controls.end() && !it->applied && clock.elapsed() - it->lastAttemptMs >= kRetryIntervalMs)
            applyControl(*it);
    };

    // DPIを切り替える入力は、切り替え先を決めるGUIスレッドへ知らせる。結果は設定の更新として戻ってくる。
    auto requestDeviceAction = [this](const QString &deviceId, uint32_t action) {
        if (action == 0)
            return;
        QMetaObject::invokeMethod(
            this, [this, deviceId, action] { emit dpiActionRequested(deviceId, action); }, Qt::QueuedConnection);
    };

    auto forwardKey = [&](const QString &deviceId, uint32_t code, int32_t value) {
        QString controlId;
        uint32_t action = 0;
        writeUinputEvents(outputFd(deviceId), engines[deviceId].processKey(code, value, &controlId, &action));
        requestDeviceAction(deviceId, action);
        if (!controlId.isEmpty() && (value == 0 || value == 1))
            notifyActivity(deviceId, controlId, value == 1);
    };

    auto readEvdev = [&](OpenSource &source) {
        const QString &deviceId = source.target.deviceId;
        struct input_event ie{};
        while (::read(source.fd, &ie, sizeof(ie)) == sizeof(ie)) {
            if (source.target.kind == SourceKind::Stick) {
                if (ie.type != EV_ABS)
                    continue;
                QString sector;
                const QList<OutputEvent> out = engines[deviceId].processStickAxis(ie.code, ie.value, &sector);
                writeUinputEvents(outputFd(deviceId), out);
                if (sector != source.stickSector) {
                    if (!source.stickSector.isEmpty())
                        notifyActivity(deviceId, source.stickSector, false);
                    if (!sector.isEmpty())
                        notifyActivity(deviceId, sector, true);
                    source.stickSector = sector;
                }
            } else if (ie.type == EV_KEY) {
                forwardKey(deviceId, ie.code, ie.value);
            } else if (ie.type == EV_REL) {
                QString controlId;
                uint32_t action = 0;
                writeUinputEvents(outputFd(deviceId), engines[deviceId].processRel(ie.code, ie.value, &controlId, &action));
                requestDeviceAction(deviceId, action);
                if (!controlId.isEmpty())
                    notifyActivity(deviceId, controlId, true);
            }
        }
    };

    auto readHidraw = [&](OpenSource &source) {
        const QString deviceId = source.target.deviceId;
        uint8_t report[64];
        ssize_t size = 0;
        while ((size = ::read(source.fd, report, sizeof(report))) > 0) {
            if (source.target.kind == SourceKind::RawMouse) {
                // チルトは、マウス用のレポートの先頭バイトにある、記述子上は使われていないビットで届く。
                const uint8_t bits = report[0] & (kRawTiltLeftBit | kRawTiltRightBit);
                const uint8_t changed = bits ^ source.tiltBits;
                source.tiltBits = bits;
                if (changed & kRawTiltLeftBit)
                    forwardKey(deviceId, kCodeTiltLeft, (bits & kRawTiltLeftBit) ? 1 : 0);
                if (changed & kRawTiltRightBit)
                    forwardKey(deviceId, kCodeTiltRight, (bits & kRawTiltRightBit) ? 1 : 0);
            } else if (report[0] == kButtonReportId) {
                // 押しているボタンの番号が並ぶ。設定を書いた後は離した番号が残ることがあるので、個数の増減で押下と解放を見分ける。
                QHash<uint8_t, int> counts;
                for (ssize_t i = 1; i < size; ++i) {
                    if (report[i] != 0)
                        ++counts[report[i]];
                }
                const QHash<uint8_t, int> previous = source.buttonCounts;
                source.buttonCounts = counts;
                for (auto it = previous.begin(); it != previous.end(); ++it) {
                    if (counts.value(it.key()) < it.value())
                        forwardKey(deviceId, kCodeVendorButton + it.key(), 0);
                }
                for (auto it = counts.begin(); it != counts.end(); ++it) {
                    if (it.value() > previous.value(it.key()))
                        forwardKey(deviceId, kCodeVendorButton + it.key(), 1);
                }
            } else if (size >= 3 && report[0] == kLinkReportId && report[1] == kPanelEvent) {
                setPlate(deviceId, sidePlateFromPanelType(report[2]));
            } else if (size >= 3 && report[0] == kLinkReportId && report[1] == kLinkEvent && report[2] == kLinkConnected) {
                // 無線マウスがつながり直した。電源を入れ直した本体は通常モードに戻っている。
                auto it = controls.find(deviceId);
                if (it != controls.end())
                    applyControl(*it);
            }
        }
    };

    syncEngines();

    while (!m_stopRequested.load()) {
        if (m_configDirty.exchange(false))
            syncEngines();
        if (m_targetsDirty.exchange(false))
            syncTargets();

        std::vector<struct pollfd> fds;
        const auto sourceCount = static_cast<size_t>(sources.size());
        fds.reserve(sourceCount + static_cast<size_t>(waitingFds.size()) + 1);
        fds.push_back({m_wakeFd, POLLIN, 0});
        for (const auto &source : sources)
            fds.push_back({source.fd, POLLIN, 0});
        for (const int fd : std::as_const(waitingFds))
            fds.push_back({fd, POLLIN, 0});

        const int ready = ::poll(fds.data(), static_cast<nfds_t>(fds.size()), -1);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            break;
        }

        if (fds[0].revents & POLLIN) {
            uint64_t val = 0;
            [[maybe_unused]] const ssize_t r = ::read(m_wakeFd, &val, sizeof(val));
            continue;
        }

        // 待っていた経路でキーが離されたか、経路が抜かれたら、経路を開き直す。届いた入力は読み捨てる。
        for (size_t i = sourceCount + 1; i < fds.size(); ++i) {
            if (fds[i].revents == 0)
                continue;
            struct input_event ie{};
            while (::read(fds[i].fd, &ie, sizeof(ie)) == sizeof(ie)) {
            }
            if ((fds[i].revents & (POLLERR | POLLHUP | POLLNVAL)) || !hasHeldKey(fds[i].fd))
                m_targetsDirty.store(true);
        }

        // 後ろから見るので、抜かれた経路を途中で外しても残りの番号はずれない。
        for (size_t i = sourceCount; i >= 1; --i) {
            const qsizetype index = static_cast<qsizetype>(i - 1);
            if (fds[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                dropSource(index);
                continue;
            }
            if (!(fds[i].revents & POLLIN))
                continue;
            OpenSource &source = sources[index];
            retryControl(source.target.deviceId);
            if (source.target.kind == SourceKind::Evdev || source.target.kind == SourceKind::Stick)
                readEvdev(source);
            else
                readHidraw(source);
        }
    }

    // 仮想デバイスを壊す前に、押したままのキーをすべて離す。終了時に修飾キーや
    // ボタンが押されたまま残らないようにする。
    for (auto it = engines.begin(); it != engines.end(); ++it)
        writeUinputEvents(outputFd(it.key()), it.value().releaseAll());

    for (const auto &source : std::as_const(sources)) {
        if (source.target.kind == SourceKind::Evdev || source.target.kind == SourceKind::Stick)
            ::ioctl(source.fd, EVIOCGRAB, 0);
        ::close(source.fd);
    }
    for (const int fd : std::as_const(waitingFds))
        ::close(fd);
    for (const auto &state : std::as_const(controls))
        restoreControl(state);
    for (const int fd : {inputFd, keyboardFd}) {
        ::ioctl(fd, UI_DEV_DESTROY);
        ::close(fd);
    }
}

} // namespace omapse
