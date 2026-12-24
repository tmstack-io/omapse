#include "devicemode.h"

namespace razermap {

namespace {

constexpr uint8_t kDeviceClass = 0x00;
constexpr uint8_t kSetDeviceMode = 0x04;
constexpr uint8_t kDriverMode = 0x03;
constexpr uint8_t kGetSidePanel = 0xb9;

// 命令IDの最上位ビットを立てると、同じ項目の読み取りになる。
constexpr uint8_t kReadFlag = 0x80;

constexpr uint8_t kKeypadClass = 0x02;
constexpr uint8_t kSetStickOutput = 0x44;
constexpr uint8_t kSetStickDirection = 0x45;
constexpr uint8_t kDpiClass = 0x04;
constexpr uint8_t kSetDpiStages = 0x06;
// ステージ一覧の読み取りでは、ステージ数に関係なくこの長さを要求する。
constexpr uint8_t kDpiStagesReadSize = 0x50;
// ステージ一覧は、プロファイル・有効なステージ・ステージ数の3バイトに、1ステージ7バイトが続く。
constexpr int kDpiHeaderSize = 3;
constexpr int kDpiStageSize = 7;

// 機器が実際に使う設定は、本体メモリのプロファイル1にある。
constexpr uint8_t kActiveProfile = 0x01;

QByteArray bytes(std::initializer_list<uint8_t> values) {
    QByteArray result;
    for (uint8_t value : values)
        result.append(static_cast<char>(value));
    return result;
}

} // namespace

RazerCommand deviceModeCommand(bool driverMode) {
    return {kDeviceTransactionId, kDeviceClass, kSetDeviceMode, 2, bytes({driverMode ? kDriverMode : uint8_t(0), 0})};
}

RazerCommand sidePanelQuery() {
    return {kDeviceTransactionId, kDeviceClass, kGetSidePanel, 1, {}};
}

QString sidePlateFromPanelType(uint8_t type) {
    switch (type) {
    case 0x00:
        return QStringLiteral("none");
    case 0x01:
        return QStringLiteral("2");
    case 0x03:
        return QStringLiteral("12");
    case 0x04:
        return QStringLiteral("6");
    }
    return {};
}

RazerCommand stickDirectionQuery() {
    return {kDeviceTransactionId, kKeypadClass, kSetStickDirection | kReadFlag, 2, bytes({kActiveProfile, 0})};
}

RazerCommand stickOutputQuery() {
    return {kDeviceTransactionId, kKeypadClass, kSetStickOutput | kReadFlag, 2, bytes({kActiveProfile, 0})};
}

RazerCommand stickRestoreCommand(const RazerCommand &query, uint8_t value) {
    return {kDeviceTransactionId, query.commandClass, uint8_t(query.commandId & ~kReadFlag), 2, bytes({kActiveProfile, value})};
}

RazerCommand stickDirectionCommand(bool rotated) {
    return {kDeviceTransactionId, kKeypadClass, kSetStickDirection, 2, bytes({kActiveProfile, uint8_t(rotated ? 1 : 0)})};
}

RazerCommand stickOutputCommand(bool right) {
    // 機器の値は、00が右スティック、01が左スティック。
    return {kDeviceTransactionId, kKeypadClass, kSetStickOutput, 2, bytes({kActiveProfile, uint8_t(right ? 0 : 1)})};
}

RazerCommand dpiStagesQuery() {
    return {kDeviceTransactionId, kDpiClass, kSetDpiStages | kReadFlag, kDpiStagesReadSize, bytes({kActiveProfile})};
}

std::optional<DpiStages> parseDpiStages(const QByteArray &arguments) {
    if (arguments.size() < kDpiHeaderSize)
        return std::nullopt;
    const int count = static_cast<uint8_t>(arguments[2]);
    // 有効なステージは1から数えて届く。
    const int active = static_cast<uint8_t>(arguments[1]) - 1;
    if (count < 1 || active < 0 || active >= count || arguments.size() < kDpiHeaderSize + count * kDpiStageSize)
        return std::nullopt;
    DpiStages result;
    result.active = active;
    for (int i = 0; i < count; ++i) {
        const auto *stage = reinterpret_cast<const uint8_t *>(arguments.constData()) + kDpiHeaderSize + i * kDpiStageSize;
        result.stages.append({uint16_t(stage[1] << 8 | stage[2]), uint16_t(stage[3] << 8 | stage[4])});
    }
    return result;
}

RazerCommand dpiStagesCommand(const DpiStages &stages) {
    const int count = stages.stages.size();
    // 有効なステージは1から、各ステージの番号は0から数えて書く（Synapseの書き込みと同じ）。
    QByteArray arguments = bytes({kActiveProfile, uint8_t(stages.active + 1), uint8_t(count)});
    for (int i = 0; i < count; ++i) {
        const auto &[x, y] = stages.stages[i];
        arguments += bytes({uint8_t(i), uint8_t(x >> 8), uint8_t(x & 0xff), uint8_t(y >> 8), uint8_t(y & 0xff), 0, 0});
    }
    return {kDeviceTransactionId, kDpiClass, kSetDpiStages, uint8_t(arguments.size()), arguments};
}

} // namespace razermap
