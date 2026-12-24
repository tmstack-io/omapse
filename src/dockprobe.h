#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <cstdint>

namespace razermap {

/// Mouse Dock Proの登録枠1つ分。空の枠は含めない。
struct DockSlot {
    uint16_t productId = 0; ///< 登録されているマウスの製品番号
    bool available = false; ///< マウス本体がDockに応答しているか

    bool operator==(const DockSlot &other) const {
        return productId == other.productId && available == other.available;
    }
};

/// Dockへの問い合わせ結果。errorが空なら成功。
struct DockQueryResult {
    QList<DockSlot> paired;
    QString error;

    bool operator==(const DockQueryResult &other) const { return paired == other.paired && error == other.error; }
};

/// 登録枠の一覧を尋ねる90バイトのレポートを作る。
QByteArray buildDockSlotQuery();

/// 問い合わせへの応答（90バイト）を登録枠の一覧に直す。
DockQueryResult parseDockSlotResponse(const QByteArray &report);

/// hidraw経由でDockに登録枠を問い合わせる。応答を待つので、GUIスレッドでは呼ばない。
DockQueryResult queryDockSlots(const QString &hidrawPath);

} // namespace razermap
