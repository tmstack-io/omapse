#pragma once

#include "config.h"
#include "devices.h"

#include <QHash>
#include <QList>
#include <QSet>

#include <cstdint>

namespace omapse {

struct OutputEvent {
    uint16_t type = 0;
    uint16_t code = 0;
    int32_t value = 0;

    bool operator==(const OutputEvent &other) const {
        return type == other.type && code == other.code && value == other.value;
    }
};

// 1台のRazer機器の入力を、uinputへ出すイベントに変換する状態機械。
// 入出力は持たない。押されている入力と、そのとき出したキーを覚えておくので、
// 押している途中でプロファイルが切り替わっても、離したときには押したときと同じ
// キーを離す。スティックの軸は、4方向と8方向のモードで向きごとのキーに変える。
// Hypershiftのボタンを押している間は、プロファイルのHypershiftレイヤーの割り当てを使う。そこに割り当てのない入力は、
// 機器の定義にある組み合わせのキー（hypershiftOutput）か、標準レイヤーと同じ動作になる。レイヤーは押した時点で決める。
class RemapEngine {
public:
    explicit RemapEngine(const DeviceSpec *spec = nullptr);

    void setDevice(const DeviceSpec *spec);
    QList<OutputEvent> setProfile(const Profile &profile, const QString &sidePlate = {});

    /// キーやボタンの押下（value 1）、解放（0）、リピート（2）を変換する。
    /// codeはevdevのコードか、devices.hの合成の入力コード。
    /// 押した入力の動作がDPIの切り替えなら、キーは出さず、deviceActionにその動作（kCodeDpi…）を入れる。
    QList<OutputEvent> processKey(uint32_t code, int32_t value, QString *matchedControlId = nullptr,
                                  uint32_t *deviceAction = nullptr);
    QList<OutputEvent> processRel(uint16_t relCode, int32_t value, QString *matchedControlId = nullptr,
                                  uint32_t *deviceAction = nullptr);
    /// スティックの軸の値（-32768〜32767）を受け取り、向きが変わったらキーを出す。
    /// プロファイルの出力先と違う側の軸と、アナログモードのときの軸は無視する。
    QList<OutputEvent> processStickAxis(uint16_t absCode, int32_t value, QString *matchedControlId = nullptr);
    QList<OutputEvent> releaseAll();

private:
    struct HeldTranslation {
        bool swallowed = false;
        QList<uint16_t> codes;
    };

    bool hypershiftActive() const { return !m_hypershiftHeld.isEmpty(); }
    BindingAction activeBinding(const QString &controlId) const;
    bool usesBuiltInCombo(const ControlSpec &ctrl) const;
    QList<uint16_t> resolveControlCodes(const QString &controlId) const;
    uint32_t deviceActionFor(const QString &controlId) const;
    bool wheelReplaced(const ControlSpec &ctrl) const;
    QList<uint16_t> stickCodesFor(const QString &sector) const;
    QString stickSector() const;
    /// 軸の値か斜め入力の幅が変わったときに、今の向きに合わせて押下中のキーを更新する。
    QList<OutputEvent> updateStickSector(QString *matchedControlId);
    QList<OutputEvent> resetStickState();

    const DeviceSpec *m_spec = nullptr;
    Profile m_profile;
    QString m_sidePlate;
    QHash<uint32_t, HeldTranslation> m_held;
    QSet<uint32_t> m_hypershiftHeld; // 押している最中の、Hypershiftのボタンの入力コード

    // スティックの状態。
    int32_t m_stickX = 0;
    int32_t m_stickY = 0;
    QString m_stickSector;
    QList<uint16_t> m_stickHeldCodes;
};

} // namespace omapse
