#include "dockprobe.h"

#include "razerreport.h"

namespace razermap {

namespace {

// 応答の並び。問い合わせ内容はOpenRazerのPR #2937で解析されたもの。
constexpr int kStatus = 0;
constexpr int kDataSize = 5;
constexpr int kCommandClass = 6;
constexpr int kCommandId = 7;
constexpr int kArguments = 8;
constexpr int kChecksum = 88;

constexpr uint8_t kStatusSuccessful = 0x02;

constexpr uint8_t kDockTransactionId = 0x3f;
constexpr uint8_t kSlotQueryClass = 0x00;
constexpr uint8_t kSlotQueryId = 0xbf;
constexpr uint8_t kSlotQuerySize = 0x1f;
constexpr uint16_t kEmptySlot = 0xffff;

} // namespace

QByteArray buildDockSlotQuery() {
    return buildRazerReport({kDockTransactionId, kSlotQueryClass, kSlotQueryId, kSlotQuerySize, {}});
}

DockQueryResult parseDockSlotResponse(const QByteArray &report) {
    DockQueryResult result;
    auto byte = [&](int index) { return static_cast<uint8_t>(report[index]); };

    if (report.size() != kRazerReportSize) {
        result.error = QString("unexpected response length %1").arg(report.size());
        return result;
    }
    if (byte(kStatus) != kStatusSuccessful || byte(kCommandClass) != kSlotQueryClass || byte(kCommandId) != kSlotQueryId) {
        result.error = QString("unexpected response (status %1, command %2:%3)")
                           .arg(byte(kStatus), 2, 16, QLatin1Char('0'))
                           .arg(byte(kCommandClass), 2, 16, QLatin1Char('0'))
                           .arg(byte(kCommandId), 2, 16, QLatin1Char('0'));
        return result;
    }
    // 引数は、枠の数に続けて枠ごとに3バイト（応答の有無、製品番号の上位、下位）。
    const int dataSize = byte(kDataSize);
    const int count = dataSize >= 1 ? byte(kArguments) : -1;
    if (count < 0 || 1 + 3 * count > dataSize || kArguments + dataSize > kChecksum) {
        result.error = QString("malformed slot list (size %1)").arg(dataSize);
        return result;
    }
    for (int i = 0; i < count; ++i) {
        const int at = kArguments + 1 + 3 * i;
        const uint16_t productId = static_cast<uint16_t>((byte(at + 1) << 8) | byte(at + 2));
        if (productId != kEmptySlot)
            result.paired.append({productId, byte(at) == 1});
    }
    return result;
}

DockQueryResult queryDockSlots(const QString &hidrawPath) {
    RazerHid hid(hidrawPath);
    DockQueryResult result;
    const QByteArray response = hid.exchange(buildDockSlotQuery(), &result.error);
    if (response.isEmpty())
        return result;
    return parseDockSlotResponse(response);
}

} // namespace razermap
