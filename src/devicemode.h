#pragma once

#include "razerreport.h"

#include <QList>
#include <QPair>
#include <QString>

#include <cstdint>
#include <optional>

namespace razermap {

// 機器宛の命令に使うトランザクションID。Dockやレシーバー経由でも、この値ならマウス本体に届く。
constexpr uint8_t kDeviceTransactionId = 0x1f;

/// デバイスモードを切り替える命令。ドライバーモードの機器は、本体メモリの割り当てを使わず、
/// 決まった入力を送る。通常モードでは本体メモリの割り当てどおりに動く。
RazerCommand deviceModeCommand(bool driverMode);

/// 付いているサイドパネルの種類を読む命令。応答の1バイト目が種類。
RazerCommand sidePanelQuery();

/// 機器が知らせるサイドパネルの種類を、機器の定義のプレート名（"2"・"6"・"12"）にする。
/// パネルが付いていなければ"none"、知らない種類なら空を返す。
QString sidePlateFromPanelType(uint8_t type);

/// スティックの向きと出力先を読む命令。応答の2バイト目が値で、書く命令の引数と同じ意味を持つ。
RazerCommand stickDirectionQuery();
RazerCommand stickOutputQuery();

/// 読んだ値をそのまま書き戻す命令。queryは、値を読んだときの命令。
RazerCommand stickRestoreCommand(const RazerCommand &query, uint8_t value);

/// スティックの向きを書く命令。rotatedなら回転後、そうでなければ回転前の向きで軸が届く。
RazerCommand stickDirectionCommand(bool rotated);

/// スティックの出力先を書く命令。rightなら右スティック、そうでなければ左スティックの軸として届く。
RazerCommand stickOutputCommand(bool right);

/// マウスのDPIのステージ一覧。機器は、有効なステージのDPIで動く。
struct DpiStages {
    QList<QPair<uint16_t, uint16_t>> stages; ///< ステージごとの横と縦のDPI
    int active = 0;                          ///< 有効なステージ。0から数える

    bool operator==(const DpiStages &other) const { return stages == other.stages && active == other.active; }
};

/// 機器が実際に使っているDPIのステージ一覧を読む命令。
RazerCommand dpiStagesQuery();

/// dpiStagesQueryの応答の引数を読む。形が合わなければ空を返す。
std::optional<DpiStages> parseDpiStages(const QByteArray &arguments);

/// DPIのステージ一覧を書く命令。機器はすぐに有効なステージのDPIへ切り替わる。
RazerCommand dpiStagesCommand(const DpiStages &stages);

} // namespace razermap
