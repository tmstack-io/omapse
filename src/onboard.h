#pragma once

#include "razerreport.h"

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>

#include <cstdint>

namespace razermap {

/// 本体メモリのボタン割り当ての種別。名前はSynapseの呼び方に合わせる。
enum class AssignmentKind : uint8_t {
    Off = 0x00,
    MouseButton = 0x01,     ///< データは1バイト（左クリックが01、右クリックが02など）
    Key = 0x02,             ///< データは修飾キーとHIDキーコードの2バイト
    Dpi = 0x06,
    Profile = 0x07,
    HyperShift = 0x0c,
    Turbo = 0x0e,
    ScrollWheelMode = 0x12,
};

/// 本体メモリのボタン割り当て1件。
struct ButtonAssignment {
    uint8_t profile = 0;
    uint8_t button = 0;
    uint8_t layer = 0;    ///< 0が通常、1がHyperShift
    uint8_t kind = 0;     ///< AssignmentKindの値。未知の値もそのまま持つ
    uint8_t dataSize = 0; ///< 機器が返した長さ。工場出荷時の値は、実際のデータより短い1を返す
    QByteArray data;      ///< 5バイト。dataSizeでは切り詰めない

    bool operator==(const ButtonAssignment &other) const {
        return profile == other.profile && button == other.button && layer == other.layer && kind == other.kind
               && dataSize == other.dataSize && data == other.data;
    }
};

/// 本体メモリのボタン1つ。nameはSynapseの内部名。
struct OnboardButton {
    uint8_t id = 0;
    const char *name = "";
};

/// 本体メモリから読んだ割り当ての一式。errorが空なら成功。
struct OnboardSnapshot {
    QList<uint8_t> profiles;
    QList<ButtonAssignment> assignments;
    QString error;

    QJsonObject toJson() const;
};

/// Naga V3 Proが本体メモリに割り当てを持つボタン。付けていないサイドパネルの分も含む。
QList<OnboardButton> nagaV3ProOnboardButtons();

/// 種別の名前。未知の値は16進で返す。
QString assignmentKindName(uint8_t kind);

/// プロファイルIDの一覧を尋ねる命令。
RazerCommand profileListQuery(uint8_t transactionId);

/// プロファイルIDの一覧の応答を読む。先頭の1バイトは最大数なので除く。
QList<uint8_t> parseProfileList(const QByteArray &arguments);

/// ボタン1つの割り当てを尋ねる命令。
RazerCommand assignmentQuery(uint8_t transactionId, uint8_t profile, uint8_t button, uint8_t layer);

/// 割り当ての応答を読む。応答のレイヤーの欄は要求と一致しないので、要求したレイヤーを渡す。
/// 長さが足りない、または別のボタンへの応答なら、errorに理由を入れてfalseを返す。
bool parseAssignment(const QByteArray &arguments, uint8_t profile, uint8_t button, uint8_t layer,
                     ButtonAssignment *assignment, QString *error);

/// 全プロファイル、両レイヤーの割り当てを読む。送るのは読み取り命令だけで、本体は書き換えない。
OnboardSnapshot readOnboardAssignments(RazerHid &hid, uint8_t transactionId, const QList<OnboardButton> &buttons);

} // namespace razermap
