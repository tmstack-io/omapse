#include "backend.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QUuid>

#include <algorithm>

using namespace omapse;

namespace {

QString slugify(const QString &text) {
    QString s = text.trimmed().toLower();
    s.replace(QRegularExpression("[^a-z0-9]+"), "-");
    s.remove(QRegularExpression("^-+|-+$"));
    return s.isEmpty() ? "profile" : s;
}

} // namespace

Backend::Backend(const QString &configPath, Mode mode, QObject *parent, const QString &hyprctl,
                 const QString &hyprlandSocket, const QString &daemonSocket)
    : QObject(parent),
      m_configPath(configPath.isEmpty() ? AppConfig::defaultPath() : configPath),
      m_mode(mode),
      m_hyprland(this, hyprctl, hyprlandSocket, mode != Mode::Detached),
      m_runner(this, mode == Mode::Hardware) {
    m_config = AppConfig::load(m_configPath, &m_configReadError);

    // 設定は画面とデーモンのどちらも書き換えるので、相手が保存したら読み直す。保存はファイルの置き換えで、
    // ディレクトリの変更として届く。ファイルも見張るのは、手で上書きされた場合のため。
    m_configDebounce.setSingleShot(true);
    m_configDebounce.setInterval(50);
    connect(&m_configDebounce, &QTimer::timeout, this, &Backend::reloadConfig);
    connect(&m_configWatcher, &QFileSystemWatcher::directoryChanged, &m_configDebounce, qOverload<>(&QTimer::start));
    connect(&m_configWatcher, &QFileSystemWatcher::fileChanged, &m_configDebounce, qOverload<>(&QTimer::start));
    const QString configDir = QFileInfo(m_configPath).absolutePath();
    if (QDir().mkpath(configDir))
        m_configWatcher.addPath(configDir);
    if (QFile::exists(m_configPath))
        m_configWatcher.addPath(m_configPath);

    for (const auto &spec : supportedDevices())
        m_effectiveProfiles.insert(spec.id, m_config.devices.value(spec.id).activeProfileId);

    // 起動時は、今つながっている機器を優先して選ぶ。
    const auto detected = m_runner.detectedDevices();
    if (!detected.isEmpty() && !detected.contains(m_selectedDeviceId))
        m_selectedDeviceId = detected.firstKey();

    ensureValidSelection();

    m_activityClear.setSingleShot(true);
    m_activityClear.setInterval(350);
    connect(&m_activityClear, &QTimer::timeout, this, [this] {
        if (!m_activeControlId.isEmpty()) {
            m_activeControlId.clear();
            emit activityChanged();
        }
    });

    connect(&m_hyprland, &HyprlandWatcher::activeWindowChanged, this,
            [this](const QString &cls, const QString &) {
                applyWindowSwitch(cls);
                emit windowChanged();
            });
    connect(&m_hyprland, &HyprlandWatcher::connectionChanged, this, &Backend::windowChanged);
    connect(&m_hyprland, &HyprlandWatcher::keyboardLayoutReceived, this, [this](const KeyboardLayout &layout) {
        if (layout == m_keyboardLayout)
            return;
        m_keyboardLayout = layout;
        m_keyLabels = KeyLabels(layout);
        emit stateChanged();
    });
    connect(&m_hyprland, &HyprlandWatcher::clientsReceived, this,
            [this](const QList<QPair<QString, QString>> &clients) {
                // 連動アプリの候補なので、同じアプリのウィンドウは1つにまとめ、Omapse自身は出さない。
                QVariantList apps;
                QStringList seen{QStringLiteral("omapse")};
                for (const auto &[cls, title] : clients) {
                    if (cls.isEmpty() || seen.contains(cls))
                        continue;
                    seen.append(cls);
                    apps.append(QVariantMap{{"appClass", cls}, {"title", title}});
                }
                m_openApps = apps;
                emit openAppsChanged();
            });

    connect(&m_runner, &EvdevRunner::devicesChanged, this, [this] {
        emit stateChanged();
        emit engineChanged();
    });
    // 機器ごとの「リマップ中」も変わるので、機器一覧も更新する。
    connect(&m_runner, &EvdevRunner::runningChanged, this, [this] {
        emit stateChanged();
        emit engineChanged();
    });
    connect(&m_runner, &EvdevRunner::errorChanged, this, &Backend::engineChanged);
    connect(&m_runner, &EvdevRunner::dpiActionRequested, this, &Backend::handleDpiAction);
    connect(&m_runner, &EvdevRunner::dpiStagesRead, this, &Backend::importDpiStages);
    connect(&m_runner, &EvdevRunner::controlActivity, this, &Backend::controlActivity);

    if (m_mode == Mode::Client) {
        m_client = new DaemonClient(daemonSocket.isEmpty() ? daemonSocketPath() : daemonSocket, this);
        connect(m_client, &DaemonClient::stateReceived, this, [this](const RuntimeState &state) {
            m_remote = state;
            // 最初に状態が届いたときも、今つながっている機器を優先して選ぶ。
            if (!m_pickedConnectedDevice) {
                m_pickedConnectedDevice = true;
                if (!state.devices.isEmpty() && !state.devices.contains(m_selectedDeviceId)) {
                    m_selectedDeviceId = state.devices.firstKey();
                    m_selectedControlId.clear();
                    ensureValidSelection();
                }
            }
            emit stateChanged();
            emit engineChanged();
        });
        connect(m_client, &DaemonClient::connectedChanged, this, [this] {
            if (!m_client->connected()) {
                m_remote = {};
            } else {
                m_daemonError.clear();
                if (m_windowActive)
                    m_client->requestPresence(true);
            }
            emit stateChanged();
            emit engineChanged();
        });
        connect(m_client, &DaemonClient::activity, this, &Backend::noteActivity);
    }
}

RuntimeState Backend::runtimeState() const {
    if (m_mode == Mode::Client)
        return m_remote;
    RuntimeState state;
    state.known = m_mode == Mode::Hardware;
    state.running = m_runner.running();
    state.querying = m_runner.querying();
    state.permissions = m_runner.permissionStatus();
    state.dockStatus = m_runner.dockStatus();
    state.dockError = m_runner.dockError();
    state.unsupportedDockProductId = m_runner.unsupportedDockProductId();
    state.lastError = m_runner.lastError();
    state.devices = m_runner.detectedDevices();
    for (const auto &spec : supportedDevices()) {
        const QString plate = m_runner.attachedSidePlate(spec.id);
        if (!plate.isEmpty())
            state.attachedPlates.insert(spec.id, plate);
    }
    state.profiles = m_effectiveProfiles;
    return state;
}

QString Backend::effectiveProfile(const QString &deviceId) const {
    // 画面は、デーモンが実際に使っているプロファイルを出す。
    if (m_remote.known)
        return m_remote.profiles.value(deviceId);
    return m_effectiveProfiles.value(deviceId, m_config.devices.value(deviceId).activeProfileId);
}

void Backend::noteActivity(const QString &deviceId, const QString &controlId, bool pressed) {
    if (deviceId != m_selectedDeviceId)
        return;
    m_activeControlId = pressed ? controlId : QString();
    if (pressed)
        m_activityClear.start();
    emit activityChanged();
}

void Backend::reloadConfig() {
    // 置き換えられたファイルは見張りから外れるので、見張り直す。
    if (QFile::exists(m_configPath) && !m_configWatcher.files().contains(m_configPath))
        m_configWatcher.addPath(m_configPath);
    QString error;
    const AppConfig loaded = AppConfig::load(m_configPath, &error);
    if (error != m_configReadError) {
        m_configReadError = error;
        emit engineChanged();
    }
    // 自分の保存で起きた知らせなら、中身は同じ。読めないファイルでは、今の設定を使い続ける。
    if (!error.isEmpty() || loaded.toJson() == m_config.toJson())
        return;
    m_config = loaded;
    for (auto it = m_config.devices.constBegin(); it != m_config.devices.constEnd(); ++it) {
        const DeviceConfig &dc = it.value();
        m_effectiveProfiles[it.key()] = dc.autoSwitch && !m_hyprland.windowClass().isEmpty()
                                            ? dc.resolveProfileForWindow(m_hyprland.windowClass())
                                            : dc.activeProfileId;
    }
    ensureValidSelection();
    pushRunnerConfig();
    emit stateChanged();
}

QString Backend::connectionState(const QString &deviceId) const {
    const auto detected = runtimeState().devices;
    if (!detected.contains(deviceId))
        return "offline";
    const auto &dev = detected[deviceId];
    switch (dev.link) {
    case DeviceLink::Wired:
        return "wired";
    case DeviceLink::Receiver:
        return "receiver";
    case DeviceLink::Dock:
        return dev.mouseAvailable ? "dock" : "dock-away";
    }
    return "offline";
}

QVariantList Backend::devices() const {
    static const AppConfig defaults = AppConfig::makeDefault();
    QVariantList out;
    const RuntimeState runtime = runtimeState();
    const auto &detected = runtime.devices;
    for (const auto &spec : supportedDevices()) {
        const auto dc = m_config.devices.value(spec.id);
        const Profile *prof = dc.findProfile(effectiveProfile(spec.id));
        int mapped = 0;
        if (prof) {
            for (const auto &a : prof->bindings)
                if (a.kind != ActionKind::Default)
                    ++mapped;
        }
        QVariantMap row;
        row.insert("id", spec.id);
        row.insert("name", spec.name);
        row.insert("kind", spec.kind);
        const bool readable = detected.contains(spec.id) && detected[spec.id].readable();
        row.insert("connected", detected.contains(spec.id));
        row.insert("state", connectionState(spec.id));
        row.insert("remapping", runtime.running && dc.enabled && readable);
        row.insert("enabled", dc.enabled);
        row.insert("remappedCount", mapped);
        // タブに出すのは、つながっているか、設定を変えたことがあるか、選んでいる機器。
        row.insert("listed", detected.contains(spec.id) || spec.id == m_selectedDeviceId
                                 || dc.toJson() != defaults.devices.value(spec.id).toJson());
        out.append(row);
    }
    return out;
}

bool Backend::selectedDeviceEnabled() const {
    return m_config.devices.value(m_selectedDeviceId).enabled;
}

QString Backend::selectedSidePlate() const {
    return m_config.devices.value(m_selectedDeviceId).sidePlate;
}

QString Backend::attachedSidePlate() const {
    return runtimeState().attachedPlates.value(m_selectedDeviceId);
}

QStringList Backend::availableSidePlates() const {
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    return spec ? spec->sidePlates : QStringList();
}

QString Backend::activeStickMode() const {
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    if (!spec || spec->stickModes.isEmpty())
        return {};
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const Profile *p = dc.findProfile(editProfileId());
    return p ? p->stickMode : QString("4way");
}

int Backend::diagonalWidth() const {
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const Profile *p = dc.findProfile(editProfileId());
    return p ? p->diagonalWidth : 45;
}

QString Backend::activeAnalogStick() const {
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const Profile *p = dc.findProfile(editProfileId());
    return p ? p->analogStick : QString("left");
}

bool Backend::activeStickRotated() const {
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const Profile *p = dc.findProfile(editProfileId());
    return p && p->stickRotated;
}

QStringList Backend::availableStickModes() const {
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    return spec ? spec->stickModes : QStringList();
}

bool Backend::autoSwitch() const {
    return m_config.devices.value(m_selectedDeviceId).autoSwitch;
}

int Backend::dpiMax() const {
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    return spec ? spec->dpiMax : 0;
}

QVariantList Backend::dpiStages() const {
    QVariantList out;
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    if (const Profile *p = dc.findProfile(editProfileId())) {
        for (const int dpi : p->dpiStages)
            out.append(dpi);
    }
    return out;
}

int Backend::dpiStage() const {
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const Profile *p = dc.findProfile(editProfileId());
    return p ? p->dpiStage : 0;
}

QVariantList Backend::profiles() const {
    QVariantList out;
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const QString editId = editProfileId();
    const QString inUseId = inUseProfileId();
    for (const auto &p : dc.profiles) {
        QVariantMap row;
        row.insert("id", p.id);
        row.insert("name", p.name);
        row.insert("editing", p.id == editId);
        row.insert("inUse", p.id == inUseId);
        out.append(row);
    }
    return out;
}

QString Backend::editProfileId() const {
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const QString id = m_editProfiles.value(m_selectedDeviceId);
    return dc.findProfile(id) ? id : inUseProfileId();
}

QString Backend::editProfileName() const {
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const Profile *p = dc.findProfile(editProfileId());
    return p ? p->name : QString();
}

QStringList Backend::editProfileRules() const {
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const Profile *p = dc.findProfile(editProfileId());
    return p ? p->appRules : QStringList();
}

bool Backend::editProfileIsDefault() const {
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const Profile *p = dc.findProfile(editProfileId());
    return p ? p->isDefault : true;
}

QString Backend::inUseProfileId() const {
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const QString eff = effectiveProfile(m_selectedDeviceId);
    if (dc.findProfile(eff))
        return eff;
    return dc.activeProfileId;
}

QVariantList Backend::controls() const {
    QVariantList out;
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    if (!spec)
        return out;
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const Profile *prof = dc.findProfile(editProfileId());
    const QString stickMode = activeStickMode();

    for (const auto &ctrl : controlsForVariant(*spec, dc.sidePlate, stickMode)) {
        // Hypershiftレイヤーでは、Hypershiftのボタン自身は変えられない。
        const bool locked = m_hypershiftLayer && prof && prof->isHypershiftButton(ctrl);
        const BindingAction action = !prof || locked ? BindingAction{}
                                     : m_hypershiftLayer ? prof->hypershiftBindings.value(ctrl.id)
                                                         : prof->bindings.value(ctrl.id);
        // 割り当てがないときに出すもの。Hypershiftレイヤーでは、組み込みの組み合わせか、標準レイヤーの動作。
        const QString fallback = m_hypershiftLayer ? hypershiftFallbackText(prof, ctrl) : ctrl.defaultLabel;
        QVariantMap row;
        row.insert("id", ctrl.id);
        row.insert("label", ctrl.label);
        row.insert("defaultLabel", fallback);
        row.insert("group", ctrl.group);
        row.insert("locked", locked);
        // Hypershiftレイヤーに割り当てがなく、ほかで決まる動作を表示している入力。
        row.insert("inherited", m_hypershiftLayer && !locked && action.kind == ActionKind::Default);
        row.insert("x", ctrl.x);
        row.insert("y", ctrl.y);
        row.insert("w", ctrl.w);
        row.insert("h", ctrl.h);
        row.insert("kind", actionKindToString(action.kind));
        row.insert("remapped", action.kind != ActionKind::Default);
        const QString analogLabel =
            (prof && prof->analogStick == "right") ? tr("Right Stick") : tr("Left Stick");
        row.insert("bindingText", ctrl.group == "analog"
                                      ? analogLabel
                                      : (action.kind == ActionKind::Default ? fallback : action.displayText(m_keyLabels)));
        row.insert("modifiers", action.modifiers);
        row.insert("key", action.key);
        out.append(row);
    }
    return out;
}

QVariantMap Backend::selectedControl() const {
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    if (!spec)
        return {};
    const auto *ctrl = findControl(*spec, m_selectedControlId);
    if (!ctrl)
        return {};
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const Profile *prof = dc.findProfile(editProfileId());
    const bool locked = m_hypershiftLayer && prof && prof->isHypershiftButton(*ctrl);
    const BindingAction action = !prof || locked ? BindingAction{}
                                 : m_hypershiftLayer ? prof->hypershiftBindings.value(ctrl->id)
                                                     : prof->bindings.value(ctrl->id);
    const QString fallback = m_hypershiftLayer ? hypershiftFallbackText(prof, *ctrl) : ctrl->defaultLabel;

    QVariantMap map;
    map.insert("id", ctrl->id);
    map.insert("label", ctrl->label);
    map.insert("defaultLabel", fallback);
    map.insert("group", ctrl->group);
    map.insert("locked", locked);
    map.insert("kind", actionKindToString(action.kind));
    map.insert("modifiers", action.modifiers);
    map.insert("key", action.key);
    map.insert("bindingText", action.kind == ActionKind::Default ? fallback : action.displayText(m_keyLabels));
    // 標準レイヤーの表示に添える、Hypershiftを押している間に出るもの。標準レイヤーと同じ入力では空。
    QString shiftedText;
    if (!m_hypershiftLayer && prof && !prof->isHypershiftButton(*ctrl)) {
        const BindingAction shifted = prof->hypershiftBindings.value(ctrl->id);
        if (shifted.kind != ActionKind::Default)
            shiftedText = shifted.displayText(m_keyLabels);
        else if (ctrl->hypershiftOutput != 0)
            shiftedText = hypershiftFallbackText(prof, *ctrl);
    }
    map.insert("hypershiftText", shiftedText);
    return map;
}

// Hypershiftレイヤーに割り当てのない入力が、Hypershiftを押している間に出すものの表示。
// 機器に組み込みの組み合わせがあればそのキー、なければ標準レイヤーで出すもの。
QString Backend::hypershiftFallbackText(const Profile *profile, const ControlSpec &ctrl) const {
    if (const KeyToken *key = ctrl.hypershiftOutput != 0 ? findKeyByEvdevCode(ctrl.hypershiftOutput) : nullptr)
        return key->label;
    const BindingAction action = profile ? profile->bindings.value(ctrl.id) : BindingAction{};
    return action.kind == ActionKind::Default ? ctrl.defaultLabel : action.displayText(m_keyLabels);
}

bool Backend::hasHypershiftButton() const {
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const Profile *prof = dc.findProfile(editProfileId());
    if (!spec || !prof)
        return false;
    for (const auto &ctrl : controlsForVariant(*spec, dc.sidePlate, activeStickMode())) {
        if (prof->isHypershiftButton(ctrl))
            return true;
    }
    return false;
}

QVariantList Backend::keyOptions() const {
    QVariantList out;
    QVariantList shiftedRows;
    const bool hasDpi = dpiMax() > 0;
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    const ControlSpec *selected = spec ? findControl(*spec, m_selectedControlId) : nullptr;
    // Hypershiftは、標準レイヤーの、押している間を検出できる入力にだけ割り当てられる。
    const bool hypershiftAllowed = !m_hypershiftLayer && selected && controlCanBeHeld(*selected);
    for (const auto &tok : knownKeyTokens()) {
        // DPIを切り替える動作は、切り替えられる機器でだけ選べる。
        if (tok.evdevCode == kCodeHypershift ? !hypershiftAllowed : (tok.evdevCode > 0xFFFF && !hasDpi))
            continue;
        // 文字を出すキーの並びが終わったら、Shiftを押しながら出る文字を続ける。
        if (!tok.character && !shiftedRows.isEmpty()) {
            out.append(shiftedRows);
            shiftedRows.clear();
        }
        const QString shifted = m_keyLabels.shiftedLabel(tok);
        QVariantMap row;
        row.insert("token", tok.token);
        row.insert("label", m_keyLabels.label(tok));
        // shiftはShiftを押しながら出る文字の行。shiftPairは、同じキーにShiftありとなしの両方の行があること。
        row.insert("shift", false);
        row.insert("shiftPair", !shifted.isEmpty());
        out.append(row);
        if (!shifted.isEmpty()) {
            row.insert("label", shifted);
            row.insert("shift", true);
            shiftedRows.append(row);
        }
    }
    return out;
}

bool Backend::remapperRunning() const {
    return runtimeState().running;
}

bool Backend::permissionOk() const {
    const RuntimeState runtime = runtimeState();
    if (!runtime.known)
        return true;
    return runtime.permissions.uinputWritable && runtime.permissions.unreadableDeviceIds.isEmpty();
}

QString Backend::statusMessage() const {
    const RuntimeState runtime = runtimeState();
    if (!runtime.known)
        return {};
    if (runtime.running)
        return tr("Remapper active");
    if (runtime.devices.isEmpty())
        return tr("No supported Razer devices detected");
    return tr("Ready to remap");
}

QStringList Backend::problems() const {
    QStringList out;
    if (!m_configReadError.isEmpty())
        out << tr("Could not read config: %1").arg(m_configReadError);
    if (!m_configSaveError.isEmpty())
        out << tr("Could not save config: %1").arg(m_configSaveError);
    if (!m_daemonError.isEmpty())
        out << m_daemonError;
    else if (m_client && !m_client->connected())
        out << tr("The Omapse daemon is not running, so the devices cannot be shown. Press Start to launch it.");
    const RuntimeState runtime = runtimeState();
    if (!runtime.known)
        return out;

    const auto &perm = runtime.permissions;
    if (!perm.uinputWritable)
        out << tr("Cannot create virtual input devices: /dev/uinput is not writable. Install the udev rule from the README.");
    if (!perm.unreadableDeviceIds.isEmpty()) {
        QStringList names;
        for (const QString &id : perm.unreadableDeviceIds) {
            if (const auto *spec = findDeviceSpec(id))
                names << spec->name;
        }
        out << tr("Cannot read input from %1. Install the udev rule from the README.").arg(names.join(", "));
    }
    if (runtime.dockStatus == DockStatus::Failed)
        out << tr("Could not ask the Mouse Dock Pro which mouse it carries: %1").arg(runtime.dockError);
    if (runtime.dockStatus == DockStatus::Unsupported) {
        out << tr("The mouse paired with the Mouse Dock Pro is not supported (product %1).")
                   .arg(runtime.unsupportedDockProductId, 4, 16, QLatin1Char('0'));
    }
    if (!runtime.running && !runtime.lastError.isEmpty())
        out << tr("The remapper stopped: %1").arg(runtime.lastError);
    return out;
}

int Backend::remappedCount() const {
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const Profile *prof = dc.findProfile(editProfileId());
    if (!prof)
        return 0;
    int count = 0;
    for (const auto &a : prof->bindings) {
        if (a.kind != ActionKind::Default)
            ++count;
    }
    for (const auto &a : prof->hypershiftBindings) {
        if (a.kind != ActionKind::Default)
            ++count;
    }
    return count;
}

void Backend::selectDevice(const QString &deviceId) {
    if (!findDeviceSpec(deviceId) || m_selectedDeviceId == deviceId)
        return;
    m_selectedDeviceId = deviceId;
    m_selectedControlId.clear();
    m_hypershiftLayer = false;
    ensureValidSelection();
    emit stateChanged();
}

void Backend::selectDeviceByIndex(int index) {
    // 番号は、タブに出ている機器の並びで数える。
    const QVariantList rows = devices();
    for (const QVariant &row : rows) {
        const QVariantMap device = row.toMap();
        if (device.value("listed").toBool() && index-- == 0) {
            selectDevice(device.value("id").toString());
            return;
        }
    }
}

void Backend::setDeviceEnabled(bool enabled) {
    auto &dc = m_config.devices[m_selectedDeviceId];
    if (dc.enabled == enabled)
        return;
    dc.enabled = enabled;
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::setSidePlate(const QString &plate) {
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    if (!spec || !spec->sidePlates.contains(plate))
        return;
    auto &dc = m_config.devices[m_selectedDeviceId];
    if (dc.sidePlate == plate)
        return;
    dc.sidePlate = plate;
    ensureValidSelection();
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::setStickMode(const QString &mode) {
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    if (!spec || !spec->stickModes.contains(mode))
        return;
    auto &dc = m_config.devices[m_selectedDeviceId];
    Profile *p = dc.findProfile(editProfileId());
    if (!p || p->stickMode == mode)
        return;
    p->stickMode = mode;
    if (mode == "analog")
        m_selectedControlId = "stick_analog";
    ensureValidSelection();
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::cycleStickMode() {
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    if (!spec || spec->stickModes.isEmpty())
        return;
    const QString cur = activeStickMode();
    const int idx = spec->stickModes.indexOf(cur);
    const QString next = spec->stickModes[(idx + 1) % spec->stickModes.size()];
    setStickMode(next);
}

void Backend::setDiagonalWidth(int degrees) {
    if (activeStickMode() != "4way" || !Profile::isDiagonalWidth(degrees))
        return;
    auto &dc = m_config.devices[m_selectedDeviceId];
    Profile *p = dc.findProfile(editProfileId());
    if (!p || p->diagonalWidth == degrees)
        return;
    p->diagonalWidth = degrees;
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::setAnalogStick(const QString &stick) {
    if (stick != "left" && stick != "right")
        return;
    auto &dc = m_config.devices[m_selectedDeviceId];
    Profile *p = dc.findProfile(editProfileId());
    if (!p || p->analogStick == stick)
        return;
    p->analogStick = stick;
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::setStickRotated(bool rotated) {
    auto &dc = m_config.devices[m_selectedDeviceId];
    Profile *p = dc.findProfile(editProfileId());
    if (!p || p->stickRotated == rotated)
        return;
    p->stickRotated = rotated;
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::setAutoSwitch(bool enabled) {
    auto &dc = m_config.devices[m_selectedDeviceId];
    if (dc.autoSwitch == enabled)
        return;
    dc.autoSwitch = enabled;
    if (enabled && !m_hyprland.windowClass().isEmpty())
        applyWindowSwitch(m_hyprland.windowClass());
    else
        m_effectiveProfiles[m_selectedDeviceId] = dc.activeProfileId;
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

bool Backend::addDpiStage(int dpi) {
    auto &dc = m_config.devices[m_selectedDeviceId];
    Profile *p = dc.findProfile(editProfileId());
    if (!p || dpi < kDpiMin || dpi > dpiMax() || p->dpiStages.contains(dpi) || p->dpiStages.size() >= kMaxDpiStages)
        return false;
    // 低い順に並べ直しても、有効なステージは同じDPIのままにする。
    const int current = p->dpiStages.value(p->dpiStage, dpi);
    p->dpiStages.append(dpi);
    std::sort(p->dpiStages.begin(), p->dpiStages.end());
    p->dpiStage = p->dpiStages.indexOf(current);
    persist();
    pushRunnerConfig();
    emit stateChanged();
    return true;
}

void Backend::removeDpiStage(int index) {
    auto &dc = m_config.devices[m_selectedDeviceId];
    Profile *p = dc.findProfile(editProfileId());
    if (!p || index < 0 || index >= p->dpiStages.size() || p->dpiStages.size() == 1)
        return;
    p->dpiStages.removeAt(index);
    if (index < p->dpiStage || p->dpiStage >= p->dpiStages.size())
        --p->dpiStage;
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::selectDpiStage(int index) {
    auto &dc = m_config.devices[m_selectedDeviceId];
    Profile *p = dc.findProfile(editProfileId());
    if (!p || index < 0 || index >= p->dpiStages.size() || p->dpiStage == index)
        return;
    p->dpiStage = index;
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::handleDpiAction(const QString &deviceId, uint32_t action) {
    auto &dc = m_config.devices[deviceId];
    Profile *p = dc.findProfile(m_effectiveProfiles.value(deviceId, dc.activeProfileId));
    const int count = p ? int(p->dpiStages.size()) : 0;
    if (count == 0)
        return;
    int next = p->dpiStage;
    if (action == kCodeDpiNext)
        next = (next + 1) % count;
    else if (action == kCodeDpiUp)
        next = qMin(next + 1, count - 1);
    else if (action == kCodeDpiDown)
        next = qMax(next - 1, 0);
    if (next == p->dpiStage)
        return;
    p->dpiStage = next;
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::importDpiStages(const QString &deviceId, const QString &profileId, const QList<int> &stages, int active) {
    const auto *spec = findDeviceSpec(deviceId);
    Profile *p = m_config.devices[deviceId].findProfile(profileId);
    // ユーザーが先にステージを足していたら、取り込まない。
    if (!spec || !p || !p->dpiStages.isEmpty())
        return;
    QList<int> imported;
    for (const int dpi : stages) {
        if (dpi >= kDpiMin && dpi <= spec->dpiMax && !imported.contains(dpi) && imported.size() < kMaxDpiStages)
            imported.append(dpi);
    }
    if (imported.isEmpty())
        return;
    std::sort(imported.begin(), imported.end());
    p->dpiStages = imported;
    p->dpiStage = qMax(0, int(imported.indexOf(stages.value(active))));
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::selectProfile(const QString &profileId) {
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    if (!dc.findProfile(profileId) || editProfileId() == profileId)
        return;
    m_editProfiles[m_selectedDeviceId] = profileId;
    ensureValidSelection();
    emit stateChanged();
}

void Backend::useProfile(const QString &profileId) {
    auto &dc = m_config.devices[m_selectedDeviceId];
    if (!dc.findProfile(profileId))
        return;
    dc.activeProfileId = profileId;
    if (!dc.autoSwitch)
        m_effectiveProfiles[m_selectedDeviceId] = profileId;
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

QString Backend::addProfile(const QString &name, const QString &appRule) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return {};
    auto &dc = m_config.devices[m_selectedDeviceId];
    QString id = slugify(trimmed);
    int suffix = 2;
    while (dc.findProfile(id))
        id = QString("%1-%2").arg(slugify(trimmed)).arg(suffix++);

    Profile p;
    p.id = id;
    p.name = trimmed;
    p.isDefault = false;
    for (const QString &part : appRule.split(',', Qt::SkipEmptyParts)) {
        if (!part.trimmed().isEmpty())
            p.appRules.append(part.trimmed());
    }
    dc.profiles.append(p);
    m_editProfiles[m_selectedDeviceId] = p.id;
    ensureValidSelection();
    persist();
    if (!m_hyprland.windowClass().isEmpty())
        applyWindowSwitch(m_hyprland.windowClass());
    pushRunnerConfig();
    emit stateChanged();
    return p.id;
}

void Backend::renameProfile(const QString &profileId, const QString &newName) {
    const QString trimmed = newName.trimmed();
    if (trimmed.isEmpty())
        return;
    auto &dc = m_config.devices[m_selectedDeviceId];
    if (Profile *p = dc.findProfile(profileId)) {
        p->name = trimmed;
        persist();
        emit stateChanged();
    }
}

void Backend::refreshOpenApps() {
    m_hyprland.queryClients();
}

void Backend::addProfileRule(const QString &profileId, const QString &rule) {
    const QString clean = rule.trimmed();
    auto &dc = m_config.devices[m_selectedDeviceId];
    Profile *p = dc.findProfile(profileId);
    if (!p || p->isDefault || clean.isEmpty() || p->appRules.contains(clean))
        return;
    p->appRules.append(clean);
    persist();
    if (!m_hyprland.windowClass().isEmpty())
        applyWindowSwitch(m_hyprland.windowClass());
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::removeProfileRule(const QString &profileId, const QString &rule) {
    auto &dc = m_config.devices[m_selectedDeviceId];
    Profile *p = dc.findProfile(profileId);
    if (!p || p->appRules.removeAll(rule) == 0)
        return;
    persist();
    if (!m_hyprland.windowClass().isEmpty())
        applyWindowSwitch(m_hyprland.windowClass());
    pushRunnerConfig();
    emit stateChanged();
}

bool Backend::deleteProfile(const QString &profileId) {
    auto &dc = m_config.devices[m_selectedDeviceId];
    for (int i = 0; i < dc.profiles.size(); ++i) {
        if (dc.profiles[i].id == profileId) {
            if (dc.profiles[i].isDefault)
                return false;
            dc.profiles.removeAt(i);
            const QString fallback = dc.defaultProfile() ? dc.defaultProfile()->id : QString("default");
            if (dc.activeProfileId == profileId)
                dc.activeProfileId = fallback;
            if (m_effectiveProfiles.value(m_selectedDeviceId) == profileId)
                m_effectiveProfiles[m_selectedDeviceId] = fallback;
            if (m_editProfiles.value(m_selectedDeviceId) == profileId)
                m_editProfiles.remove(m_selectedDeviceId);
            ensureValidSelection();
            persist();
            pushRunnerConfig();
            emit stateChanged();
            return true;
        }
    }
    return false;
}

void Backend::selectControl(const QString &controlId) {
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    if (!spec || !findControl(*spec, controlId) || m_selectedControlId == controlId)
        return;
    m_selectedControlId = controlId;
    emit stateChanged();
}

void Backend::setHypershiftLayer(bool hypershift) {
    if (m_hypershiftLayer == hypershift)
        return;
    m_hypershiftLayer = hypershift;
    emit stateChanged();
}

// 選んでいる入力の割り当てを書く先。表示中のレイヤーの割り当て。入力を選んでいないときと、
// Hypershiftレイヤーで変えられない入力（Hypershiftのボタン自身）ではnullptr。
QMap<QString, BindingAction> *Backend::editBindings(const ControlSpec **control) {
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    const ControlSpec *ctrl = spec ? findControl(*spec, m_selectedControlId) : nullptr;
    Profile *p = m_config.devices[m_selectedDeviceId].findProfile(editProfileId());
    if (!p || !ctrl || (m_hypershiftLayer && p->isHypershiftButton(*ctrl)))
        return nullptr;
    if (control)
        *control = ctrl;
    return m_hypershiftLayer ? &p->hypershiftBindings : &p->bindings;
}

void Backend::setBindingDefault() {
    auto *bindings = editBindings();
    if (!bindings)
        return;
    bindings->remove(m_selectedControlId);
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::setBindingDisabled() {
    auto *bindings = editBindings();
    if (!bindings)
        return;
    BindingAction action;
    action.kind = ActionKind::Disabled;
    bindings->insert(m_selectedControlId, action);
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::setBindingKeyCombo(const QStringList &modifiers, const QString &keyToken) {
    const ControlSpec *ctrl = nullptr;
    auto *bindings = editBindings(&ctrl);
    if (!bindings)
        return;
    const KeyToken *token = findKeyByToken(keyToken);
    const bool hypershift = token && token->evdevCode == kCodeHypershift;
    if (hypershift && (m_hypershiftLayer || !controlCanBeHeld(*ctrl)))
        return;
    BindingAction action;
    action.kind = ActionKind::KeyCombo;
    for (const QString &mod : knownModifiers()) {
        if (modifiers.contains(mod))
            action.modifiers.append(mod);
    }
    action.key = keyToken;
    // DPIの切り替えとHypershiftは、修飾キーと組み合わせない。
    if (token && token->evdevCode > 0xFFFF)
        action.modifiers.clear();
    if (action.modifiers.isEmpty() && action.key.isEmpty())
        return;
    bindings->insert(m_selectedControlId, action);
    // Hypershiftのボタンにした入力は、Hypershiftレイヤーの割り当てを持てない。
    if (hypershift)
        m_config.devices[m_selectedDeviceId].findProfile(editProfileId())->hypershiftBindings.remove(m_selectedControlId);
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

bool Backend::captureQtKey(int qtKey, int qtModifiers) {
    // 修飾キーだけの押下は無視する。Ctrl・Shift・Alt・Superを押したまま、
    // 割り当てるキーを押せるようにするため。
    if (qtKey == Qt::Key_Control || qtKey == Qt::Key_Shift || qtKey == Qt::Key_Alt || qtKey == Qt::Key_Meta
        || qtKey == Qt::Key_Super_L || qtKey == Qt::Key_Super_R || qtKey == Qt::Key_AltGr) {
        return false;
    }
    // テンキーは、同じ文字を出すキーと区別する。文字のキーは、押して出た文字から、今の配列でその文字を出すキーを探す。
    bool needsShift = false;
    const KeyToken *tok = (qtModifiers & Qt::KeypadModifier) ? findKeypadKeyByQtKey(qtKey) : nullptr;
    if (!tok && qtKey < Qt::Key_Escape)
        tok = m_keyLabels.tokenForCharacter(char32_t(qtKey), qtModifiers & Qt::ShiftModifier, &needsShift);
    if (!tok)
        tok = findKeyByQtKey(qtKey);
    if (!tok)
        return false;
    QStringList mods;
    if (qtModifiers & Qt::ControlModifier)
        mods << "Ctrl";
    if ((qtModifiers & Qt::ShiftModifier) || needsShift)
        mods << "Shift";
    if (qtModifiers & Qt::AltModifier)
        mods << "Alt";
    if (qtModifiers & Qt::MetaModifier)
        mods << "Super";
    setBindingKeyCombo(mods, tok->token);
    return true;
}

void Backend::resetProfileBindings() {
    auto &dc = m_config.devices[m_selectedDeviceId];
    Profile *p = dc.findProfile(editProfileId());
    if (!p)
        return;
    p->bindings.clear();
    p->hypershiftBindings.clear();
    persist();
    pushRunnerConfig();
    emit stateChanged();
}

void Backend::toggleRemapper() {
    if (m_client) {
        if (!m_client->connected())
            launchDaemon();
        else if (m_remote.running)
            m_client->requestStop();
        else
            m_client->requestStart();
        return;
    }
    if (m_runner.running())
        stopRemapper();
    else
        startRemapper();
}

void Backend::launchDaemon() {
    // 起動したデーモンは、この画面を閉じても動き続ける。
    const bool started = QProcess::startDetached(QCoreApplication::applicationFilePath(), {"daemon"});
    m_daemonError = started ? QString() : tr("Could not start the Omapse daemon.");
    emit engineChanged();
}

bool Backend::serveDaemon(const QString &socketPath, QString *error) {
    m_server = new DaemonServer(this);
    connect(m_server, &DaemonServer::startRequested, this, &Backend::startRemapper);
    connect(m_server, &DaemonServer::stopRequested, this, &Backend::stopRemapper);
    connect(m_server, &DaemonServer::presenceWanted, &m_runner, &EvdevRunner::setPresencePolling);
    connect(this, &Backend::controlActivity, m_server, &DaemonServer::publishActivity);
    const auto publish = [this] { m_server->publish(runtimeState()); };
    connect(this, &Backend::stateChanged, m_server, publish);
    connect(this, &Backend::engineChanged, m_server, publish);
    publish();
    return m_server->listen(socketPath.isEmpty() ? daemonSocketPath() : socketPath, error);
}

bool Backend::startRemapper() {
    const bool ok = m_runner.start(m_config, m_effectiveProfiles);
    emit engineChanged();
    return ok;
}

void Backend::stopRemapper() {
    m_runner.stop();
    emit engineChanged();
}

void Backend::setWindowActive(bool active) {
    m_windowActive = active;
    if (m_client)
        m_client->requestPresence(active);
    else
        m_runner.setPresencePolling(active);
}

void Backend::waitForDevices() {
    // デーモンに尋ねるときは、最初の状態が届くまでも待つ。
    const auto waiting = [this] {
        const RuntimeState runtime = runtimeState();
        return runtime.querying || (m_client && !runtime.known);
    };
    if (!waiting())
        return;
    QEventLoop loop;
    connect(this, &Backend::stateChanged, &loop, [&] {
        if (!waiting())
            loop.quit();
    });
    // 機器が応答しないときに、CLIが終わらなくなるのを防ぐ。
    QTimer::singleShot(2000, &loop, &QEventLoop::quit);
    loop.exec();
}

void Backend::refreshTranslations() {
    emit stateChanged();
    emit engineChanged();
}

QJsonObject Backend::statusJson() const {
    QJsonObject obj;
    obj.insert("configPath", m_configPath);
    obj.insert("running", remapperRunning());
    obj.insert("permissionOk", permissionOk());
    obj.insert("statusMessage", statusMessage());
    obj.insert("problems", QJsonArray::fromStringList(problems()));
    obj.insert("activeWindowClass", m_hyprland.windowClass());
    obj.insert("activeWindowTitle", m_hyprland.windowTitle());
    obj.insert("hyprlandConnected", m_hyprland.connected());
    obj.insert("config", m_config.toJson());
    return obj;
}

QJsonObject Backend::devicesJson() const {
    QJsonArray arr;
    const RuntimeState runtime = runtimeState();
    const auto &detected = runtime.devices;
    for (const auto &spec : supportedDevices()) {
        QJsonObject d;
        d.insert("id", spec.id);
        d.insert("name", spec.name);
        d.insert("kind", spec.kind);
        d.insert("connected", detected.contains(spec.id));
        d.insert("connection", connectionState(spec.id));
        if (detected.contains(spec.id)) {
            const auto &det = detected.value(spec.id);
            d.insert("hardwareName", det.hardwareName);
            d.insert("vendorId", QString("0x%1").arg(det.vendorId, 4, 16, QLatin1Char('0')));
            d.insert("productId", QString("0x%1").arg(det.productId, 4, 16, QLatin1Char('0')));
            d.insert("readable", det.readable());
            if (!spec.sidePlates.isEmpty())
                d.insert("attachedSidePlate", runtime.attachedPlates.value(spec.id));
            QJsonArray paths;
            for (const QString &p : det.eventPaths)
                paths.append(p);
            d.insert("eventPaths", paths);
        }
        arr.append(d);
    }
    QJsonObject root;
    root.insert("devices", arr);
    root.insert("permissionOk", permissionOk());
    root.insert("statusMessage", statusMessage());
    root.insert("problems", QJsonArray::fromStringList(problems()));
    return root;
}

void Backend::applyWindowSwitch(const QString &windowClass) {
    bool changed = false;
    for (auto it = m_config.devices.constBegin(); it != m_config.devices.constEnd(); ++it) {
        if (!it.value().autoSwitch)
            continue;
        const QString resolved = it.value().resolveProfileForWindow(windowClass);
        if (m_effectiveProfiles.value(it.key()) != resolved) {
            m_effectiveProfiles.insert(it.key(), resolved);
            changed = true;
        }
    }
    if (changed) {
        pushRunnerConfig();
        emit stateChanged();
    }
}

void Backend::persist() {
    const QString previous = m_configSaveError;
    m_configSaveError.clear();
    m_config.save(m_configPath, &m_configSaveError);
    if (m_configSaveError != previous)
        emit engineChanged();
}

void Backend::ensureValidSelection() {
    const auto *spec = findDeviceSpec(m_selectedDeviceId);
    if (!spec)
        return;
    const auto dc = m_config.devices.value(m_selectedDeviceId);
    const auto ctrls = controlsForVariant(*spec, dc.sidePlate, activeStickMode());
    for (const auto &c : ctrls) {
        if (c.id == m_selectedControlId)
            return;
    }
    m_selectedControlId = ctrls.isEmpty() ? QString() : ctrls.first().id;
}

void Backend::pushRunnerConfig() {
    if (m_runner.running())
        m_runner.updateConfig(m_config, m_effectiveProfiles);
}
