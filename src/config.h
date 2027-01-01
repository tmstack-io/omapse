#pragma once

#include "keylayout.h"

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace omapse {

enum class ActionKind {
    Default,
    KeyCombo,
    Disabled,
};

struct BindingAction {
    ActionKind kind = ActionKind::Default;
    QStringList modifiers; // knownModifiers()のうち使うもの。例: "Ctrl"（左）、"RAlt"（右）
    QString key;           // キーの名前。例: "KEY_C"、"BTN_MIDDLE"

    bool operator==(const BindingAction &other) const {
        return kind == other.kind && modifiers == other.modifiers && key == other.key;
    }
    /// 図に出す割り当ての表示。キーの名前はlabelsの配列に合わせる。
    QString displayText(const KeyLabels &labels) const;
    QJsonObject toJson() const;
    static BindingAction fromJson(const QJsonObject &obj);
};

struct Profile {
    QString id;
    QString name;
    QStringList appRules; // Hyprlandのウィンドウクラスのglobパターン
    bool isDefault = false;
    QString stickMode = "4way";   // Tartarusのスティック: "4way"・"8way"・"analog"
    int diagonalWidth = 45;       // 4方向で各斜めを同時入力とする角度の幅（度）
    QString analogStick = "left"; // スティックの出力先: "left"（ABS_X/Y）か"right"（ABS_RX/RY）。機器に設定する
    bool stickRotated = false;    // スティックの向きを回転後にするか。機器に設定する
    // マウスのDPIのステージ（低い順）。空なら、機器が持っているステージを初めて使うときに取り込む。機器に設定する
    QList<int> dpiStages;
    int dpiStage = 0; // 有効なステージ。dpiStagesの位置
    QMap<QString, BindingAction> bindings; // 入力のID -> 割り当て
    // Hypershiftのボタンを押している間の割り当て。ない入力は、機器に組み込みの組み合わせか、bindingsと同じ動作になる。
    QMap<QString, BindingAction> hypershiftBindings;

    /// 4方向の斜め入力で選べる幅か。
    static bool isDiagonalWidth(int degrees) { return degrees == 15 || degrees == 30 || degrees == 45; }
    /// その入力が、押している間Hypershiftレイヤーに切り替えるボタンか。bindingsと、機器の既定の動作で決まる。
    bool isHypershiftButton(const ControlSpec &ctrl) const;
    bool matchesWindow(const QString &windowClass) const;
    QJsonObject toJson() const;
    static Profile fromJson(const QJsonObject &obj);
};

struct DeviceConfig {
    QString deviceId;
    bool enabled = true;
    QString sidePlate; // Nagaのプレート: "2"・"6"・"12"
    QString activeProfileId = "default";
    bool autoSwitch = true;
    QList<Profile> profiles;

    Profile *findProfile(const QString &profileId);
    const Profile *findProfile(const QString &profileId) const;
    const Profile *defaultProfile() const;
    QString resolveProfileForWindow(const QString &windowClass) const;

    QJsonObject toJson() const;
    static DeviceConfig fromJson(const QJsonObject &obj);
};

struct AppConfig {
    int version = 1;
    QMap<QString, DeviceConfig> devices; // 機器のID -> 機器ごとの設定

    static AppConfig makeDefault();
    static QString defaultPath();
    static AppConfig load(const QString &path, QString *error = nullptr);
    bool save(const QString &path, QString *error = nullptr) const;
    QJsonObject toJson() const;
    static AppConfig fromJson(const QJsonObject &obj);
};

QString actionKindToString(ActionKind kind);
ActionKind actionKindFromString(const QString &value);

} // namespace omapse
