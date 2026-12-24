#pragma once

#include <QByteArray>
#include <QString>

#include <cstdint>

namespace razermap {

/// Razerの設定用レポートの長さ。hidrawでは、先頭にレポート番号を1バイト足して送る。
constexpr int kRazerReportSize = 90;

/// 設定用レポートで送る命令1件。
struct RazerCommand {
    uint8_t transactionId = 0; ///< 応答との対応づけに使う。Dockやレシーバーでは宛先の指定も兼ねる
    uint8_t commandClass = 0;
    uint8_t commandId = 0;     ///< 最上位ビットが1なら読み取り、0なら設定
    uint8_t dataSize = 0;      ///< 命令ごとに決まっている引数の長さ
    QByteArray arguments;      ///< dataSizeより短ければ、残りは0で埋める
};

/// 命令への応答。errorが空なら成功で、argumentsに応答の引数が入る。
struct RazerReply {
    QByteArray arguments;
    QString error;
};

/// 命令を90バイトのレポートにする。
QByteArray buildRazerReport(const RazerCommand &command);

/// 90バイトの応答を確かめて引数を取り出す。別の命令への応答、チェックサムの不一致、成功以外のステータスはエラーにする。
RazerReply parseRazerReply(const QByteArray &report, const RazerCommand &command);

/// hidrawで開いた、Razer機器の設定用インターフェース。応答を待つので、GUIスレッドでは使わない。
class RazerHid {
public:
    explicit RazerHid(const QString &hidrawPath);
    ~RazerHid();
    RazerHid(const RazerHid &) = delete;
    RazerHid &operator=(const RazerHid &) = delete;

    /// 開けなかったときの理由。開けていれば空。
    QString openError() const { return m_openError; }

    /// レポートを送り、処理中でなくなった応答の90バイトを返す。失敗したら空を返し、errorに理由を入れる。
    QByteArray exchange(const QByteArray &report, QString *error);

    /// 命令を送り、確かめた応答を返す。
    RazerReply send(const RazerCommand &command);

private:
    int m_fd = -1;
    QString m_openError;
};

} // namespace razermap
