#include "config.h"

#include "devices.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace omapse {

QString actionKindToString(ActionKind kind) {
    switch (kind) {
    case ActionKind::Default:
        return "default";
    case ActionKind::KeyCombo:
        return "key";
    case ActionKind::Disabled:
        return "disabled";
    }
    return "default";
}

ActionKind actionKindFromString(const QString &value) {
    if (value == "key")
        return ActionKind::KeyCombo;
    if (value == "disabled")
        return ActionKind::Disabled;
    return ActionKind::Default;
}

QString BindingAction::displayText(const KeyLabels &labels) const {
    if (kind == ActionKind::Disabled)
        return "Disabled";
    if (kind == ActionKind::KeyCombo) {
        const QString formatted = labels.formatKeyCombo(modifiers, key);
        return formatted.isEmpty() ? "Unassigned" : formatted;
    }
    return {};
}

QJsonObject BindingAction::toJson() const {
    QJsonObject obj;
    obj.insert("kind", actionKindToString(kind));
    if (kind == ActionKind::KeyCombo) {
        QJsonArray mods;
        for (const QString &mod : knownModifiers()) {
            if (modifiers.contains(mod))
                mods.append(mod);
        }
        obj.insert("modifiers", mods);
        obj.insert("key", key);
    }
    return obj;
}

BindingAction BindingAction::fromJson(const QJsonObject &obj) {
    BindingAction action;
    action.kind = actionKindFromString(obj.value("kind").toString());
    if (action.kind == ActionKind::KeyCombo) {
        for (const auto &v : obj.value("modifiers").toArray()) {
            const QString mod = v.toString();
            if (modifierTokenToEvdev(mod) != 0 && !action.modifiers.contains(mod))
                action.modifiers.append(mod);
        }
        action.key = obj.value("key").toString();
    }
    return action;
}

bool Profile::isHypershiftButton(const ControlSpec &ctrl) const {
    const BindingAction action = bindings.value(ctrl.id);
    if (action.kind == ActionKind::KeyCombo)
        return action.key == QLatin1String("HYPERSHIFT");
    return action.kind == ActionKind::Default && ctrl.defaultOutput == kCodeHypershift;
}

bool Profile::matchesWindow(const QString &windowClass) const {
    if (windowClass.isEmpty() || appRules.isEmpty())
        return false;
    const QString trimmedClass = windowClass.trimmed();
    for (const QString &rawRule : appRules) {
        const QString rule = rawRule.trimmed();
        if (rule.isEmpty())
            continue;
        if (rule.contains('*') || rule.contains('?')) {
            const auto pattern = QRegularExpression::wildcardToRegularExpression(rule);
            QRegularExpression re(pattern, QRegularExpression::CaseInsensitiveOption);
            if (re.match(trimmedClass).hasMatch())
                return true;
        } else if (trimmedClass.compare(rule, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

QJsonObject Profile::toJson() const {
    QJsonObject obj;
    obj.insert("id", id);
    obj.insert("name", name);
    obj.insert("isDefault", isDefault);
    if (!stickMode.isEmpty())
        obj.insert("stickMode", stickMode);
    if (diagonalWidth != 45)
        obj.insert("diagonalWidth", diagonalWidth);
    if (!analogStick.isEmpty())
        obj.insert("analogStick", analogStick);
    if (stickRotated)
        obj.insert("stickRotated", true);
    if (!dpiStages.isEmpty()) {
        QJsonArray stages;
        for (const int dpi : dpiStages)
            stages.append(dpi);
        obj.insert("dpiStages", stages);
        obj.insert("dpiStage", dpiStage);
    }
    QJsonArray rules;
    for (const QString &r : appRules) {
        if (!r.trimmed().isEmpty())
            rules.append(r.trimmed());
    }
    obj.insert("appRules", rules);

    QJsonObject map;
    for (auto it = bindings.constBegin(); it != bindings.constEnd(); ++it) {
        if (it.value().kind != ActionKind::Default)
            map.insert(it.key(), it.value().toJson());
    }
    obj.insert("bindings", map);
    QJsonObject shifted;
    for (auto it = hypershiftBindings.constBegin(); it != hypershiftBindings.constEnd(); ++it) {
        if (it.value().kind != ActionKind::Default)
            shifted.insert(it.key(), it.value().toJson());
    }
    if (!shifted.isEmpty())
        obj.insert("hypershiftBindings", shifted);
    return obj;
}

Profile Profile::fromJson(const QJsonObject &obj) {
    Profile profile;
    profile.id = obj.value("id").toString();
    profile.name = obj.value("name").toString();
    profile.isDefault = obj.value("isDefault").toBool();
    const QString mode = obj.value("stickMode").toString("4way");
    profile.stickMode = (mode == "8way" || mode == "analog") ? mode : QString("4way");
    const int width = obj.value("diagonalWidth").toInt();
    if (isDiagonalWidth(width))
        profile.diagonalWidth = width;
    const QString stick = obj.value("analogStick").toString("left");
    profile.analogStick = (stick == "right") ? QString("right") : QString("left");
    profile.stickRotated = obj.value("stickRotated").toBool();
    for (const auto &v : obj.value("dpiStages").toArray()) {
        const int dpi = v.toInt();
        if (dpi >= kDpiMin && dpi <= 0xFFFF && !profile.dpiStages.contains(dpi) && profile.dpiStages.size() < kMaxDpiStages)
            profile.dpiStages.append(dpi);
    }
    std::sort(profile.dpiStages.begin(), profile.dpiStages.end());
    profile.dpiStage = qBound(0, obj.value("dpiStage").toInt(), qMax(0, int(profile.dpiStages.size()) - 1));
    for (const auto &v : obj.value("appRules").toArray()) {
        const QString rule = v.toString().trimmed();
        if (!rule.isEmpty())
            profile.appRules.append(rule);
    }
    const QJsonObject map = obj.value("bindings").toObject();
    for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
        const BindingAction action = BindingAction::fromJson(it.value().toObject());
        if (action.kind != ActionKind::Default)
            profile.bindings.insert(it.key(), action);
    }
    const QJsonObject shifted = obj.value("hypershiftBindings").toObject();
    for (auto it = shifted.constBegin(); it != shifted.constEnd(); ++it) {
        const BindingAction action = BindingAction::fromJson(it.value().toObject());
        if (action.kind != ActionKind::Default)
            profile.hypershiftBindings.insert(it.key(), action);
    }
    return profile;
}

Profile *DeviceConfig::findProfile(const QString &profileId) {
    for (auto &p : profiles) {
        if (p.id == profileId)
            return &p;
    }
    return nullptr;
}

const Profile *DeviceConfig::findProfile(const QString &profileId) const {
    for (const auto &p : profiles) {
        if (p.id == profileId)
            return &p;
    }
    return nullptr;
}

const Profile *DeviceConfig::defaultProfile() const {
    for (const auto &p : profiles) {
        if (p.isDefault)
            return &p;
    }
    return profiles.isEmpty() ? nullptr : &profiles.first();
}

QString DeviceConfig::resolveProfileForWindow(const QString &windowClass) const {
    if (!autoSwitch)
        return activeProfileId;
    for (const auto &p : profiles) {
        if (!p.isDefault && p.matchesWindow(windowClass))
            return p.id;
    }
    if (const auto *def = defaultProfile())
        return def->id;
    return activeProfileId;
}

QJsonObject DeviceConfig::toJson() const {
    QJsonObject obj;
    obj.insert("deviceId", deviceId);
    obj.insert("enabled", enabled);
    if (!sidePlate.isEmpty())
        obj.insert("sidePlate", sidePlate);
    obj.insert("activeProfileId", activeProfileId);
    obj.insert("autoSwitch", autoSwitch);

    QJsonArray list;
    for (const auto &p : profiles)
        list.append(p.toJson());
    obj.insert("profiles", list);
    return obj;
}

DeviceConfig DeviceConfig::fromJson(const QJsonObject &obj) {
    DeviceConfig cfg;
    cfg.deviceId = obj.value("deviceId").toString();
    cfg.enabled = obj.value("enabled").toBool(true);
    cfg.sidePlate = obj.value("sidePlate").toString();
    cfg.activeProfileId = obj.value("activeProfileId").toString("default");
    cfg.autoSwitch = obj.value("autoSwitch").toBool(true);

    for (const auto &v : obj.value("profiles").toArray()) {
        Profile p = Profile::fromJson(v.toObject());
        if (!p.id.isEmpty())
            cfg.profiles.append(p);
    }
    return cfg;
}

AppConfig AppConfig::makeDefault() {
    AppConfig cfg;
    for (const auto &spec : supportedDevices()) {
        DeviceConfig dc;
        dc.deviceId = spec.id;
        dc.enabled = true;
        dc.sidePlate = spec.sidePlates.isEmpty() ? QString() : spec.sidePlates.last(); // Nagaは12ボタンのプレートを既定にする
        dc.activeProfileId = "default";
        dc.autoSwitch = true;

        Profile def;
        def.id = "default";
        def.name = "Default";
        def.isDefault = true;
        dc.profiles.append(def);

        cfg.devices.insert(spec.id, dc);
    }
    return cfg;
}

QString AppConfig::defaultPath() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    return (base.isEmpty() ? QDir::homePath() + "/.config" : base) + "/omapse/config.json";
}

AppConfig AppConfig::load(const QString &path, QString *error) {
    QFile file(path);
    if (!file.exists())
        return makeDefault();
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = file.errorString();
        return makeDefault();
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = parseError.errorString();
        return makeDefault();
    }
    return fromJson(doc.object());
}

bool AppConfig::save(const QString &path, QString *error) const {
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        if (error)
            *error = "Could not create config directory";
        return false;
    }
    // QSaveFileで一時ファイルに書いてから置き換える。直接書き込みへの切り替えを
    // 止めてあるので、書き込みに失敗しても既存の設定が途中で切れない。
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    const QByteArray payload = QJsonDocument(toJson()).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

QJsonObject AppConfig::toJson() const {
    QJsonObject root;
    root.insert("version", version);
    QJsonObject devs;
    for (auto it = devices.constBegin(); it != devices.constEnd(); ++it)
        devs.insert(it.key(), it.value().toJson());
    root.insert("devices", devs);
    return root;
}

AppConfig AppConfig::fromJson(const QJsonObject &obj) {
    AppConfig cfg = makeDefault();
    cfg.version = obj.value("version").toInt(1);
    const QJsonObject devs = obj.value("devices").toObject();
    for (const auto &spec : supportedDevices()) {
        if (!devs.contains(spec.id))
            continue;
        DeviceConfig loaded = DeviceConfig::fromJson(devs.value(spec.id).toObject());
        loaded.deviceId = spec.id;
        if (!spec.sidePlates.isEmpty() && !spec.sidePlates.contains(loaded.sidePlate))
            loaded.sidePlate = spec.sidePlates.last();
        if (loaded.profiles.isEmpty()) {
            Profile def;
            def.id = "default";
            def.name = "Default";
            def.isDefault = true;
            loaded.profiles.append(def);
        }
        if (!loaded.findProfile(loaded.activeProfileId))
            loaded.activeProfileId = loaded.profiles.first().id;
        cfg.devices.insert(spec.id, loaded);
    }
    return cfg;
}

} // namespace omapse
