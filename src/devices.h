#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <cstdint>

namespace omapse {

// evdevのキーやボタンとして届かない入力に振る、合成の入力コード。
// 物理的なキーやボタンと同じ割り当ての仕組みで扱えるようにする。
constexpr uint32_t kCodeScrollUp = 0x10001;
constexpr uint32_t kCodeScrollDown = 0x10002;
constexpr uint32_t kCodeTiltLeft = 0x10003;
constexpr uint32_t kCodeTiltRight = 0x10004;
constexpr uint32_t kCodeStickUp = 0x10005;
constexpr uint32_t kCodeStickDown = 0x10006;
constexpr uint32_t kCodeStickLeft = 0x10007;
constexpr uint32_t kCodeStickRight = 0x10008;
constexpr uint32_t kCodeStickUpLeft = 0x10011;
constexpr uint32_t kCodeStickUpRight = 0x10012;
constexpr uint32_t kCodeStickDownLeft = 0x10013;
constexpr uint32_t kCodeStickDownRight = 0x10014;
constexpr uint32_t kCodeStickAnalog = 0x10015;
// ドライバーモードの機器が通知（レポート番号04）で送るボタン。下位8ビットが機器の送る番号。
constexpr uint32_t kCodeVendorButton = 0x20000;
// キーを出す代わりに機器のDPIを切り替える動作。割り当て先と、既定の動作（defaultOutput）に使う。
constexpr uint32_t kCodeDpiNext = 0x30001; // 次のステージ。最後の次は最初に戻る
constexpr uint32_t kCodeDpiUp = 0x30002;   // 1つ上のステージ
constexpr uint32_t kCodeDpiDown = 0x30003; // 1つ下のステージ
// キーを出す代わりに、押している間だけHypershiftレイヤーの割り当てに切り替える動作。
constexpr uint32_t kCodeHypershift = 0x30004;

constexpr int kDpiMin = 100;
constexpr int kMaxDpiStages = 5;

constexpr uint16_t kRazerVendorId = 0x1532;
// Mouse Dock Proは、つながっているマウスの入力を自分の製品番号で出す。
constexpr uint16_t kMouseDockProProductId = 0x00a4;

struct ControlSpec {
    QString id;
    QString label;
    QString defaultLabel;
    QString group; // "grid"・"thumb"・"wheel"・"top"・"side"・"analog"
    uint32_t evdevCode = 0;
    QString plate;     // 空なら常に表示。Nagaのプレートなら"2"・"6"・"12"
    QString stickMode; // 空なら常に表示。または表示するモードのカンマ区切り。例: "4way,8way"
    // 機器図の中での位置と大きさ（0から1に正規化）。
    double x = 0.0;
    double y = 0.0;
    double w = 0.1;
    double h = 0.1;
    // 割り当てがないときに出すevdevのキーか、DPIの切り替えやHypershiftの動作。0なら、evdevのキーやボタンは
    // そのまま通し、合成の入力は何も出さない。
    uint32_t defaultOutput = 0;
    // Hypershiftレイヤーに割り当てがないときに、Hypershiftを押している間だけ出すevdevのキー。
    // 0なら、標準レイヤーと同じ動作になる。
    uint32_t hypershiftOutput = 0;
    // 押下と解放が同時に届く入力。押している間を検出できない。
    bool tapOnly = false;
};

struct DeviceSpec {
    QString id;
    QString name;
    QString kind; // "keypad"・"mouse"・"keyboard"
    uint16_t vendorId = 0x1532;
    QList<uint16_t> productIds;
    // productIdsのうち無線レシーバーの番号。レシーバーがあっても、本体の電源が入っているとは限らない。
    QList<uint16_t> receiverProductIds;
    QStringList nameMatches;
    QStringList sidePlates; // Naga以外は空（"2"・"6"・"12"）
    QStringList stickModes; // Tartarus以外は空（"4way"・"8way"・"analog"）
    // 機器と直接やり取りするhidrawの、USBインターフェースの番号。-1ならその経路を使わない。
    // マウスがレシーバーやDock経由のときは、レシーバーやDockのインターフェースを指す。
    int configInterface = -1;   ///< デバイスモードなどの設定命令を送る先
    int reportInterface = -1;   ///< 通知（レポート番号04のボタン、05の接続状態）が届く先
    int rawMouseInterface = -1; ///< チルトの状態が載る、マウス用の生のレポートが届く先
    /// 設定できるDPIの上限。0なら、DPIを切り替えられない機器。
    int dpiMax = 0;
    QList<ControlSpec> controls;
};

struct KeyToken {
    QString token;    // evdevのキーの名前。例: "KEY_C"、"BTN_MIDDLE"。キーを出さない動作は"DPI_NEXT"、"HYPERSHIFT"など
    QString label;    // 画面に出す名前。例: "C"、"Mouse Middle"
    uint32_t evdevCode = 0; // evdevのコード。キーを出さない動作はkCodeDpi…とkCodeHypershift
    int qtKey = 0;
    bool character = false; // 文字を出すキー。出る文字はキーボードの配列で決まり、labelはUS配列での文字
};

const QList<DeviceSpec> &supportedDevices();
const DeviceSpec *findDeviceSpec(const QString &deviceId);
const DeviceSpec *matchHardwareDevice(uint16_t vendorId, uint16_t productId, const QString &name);
QList<ControlSpec> controlsForVariant(const DeviceSpec &spec, const QString &sidePlate, const QString &stickMode = {});
const ControlSpec *findControl(const DeviceSpec &spec, const QString &controlId);
const ControlSpec *findControlByEvdevCode(const DeviceSpec &spec, const QString &sidePlate, uint32_t code,
                                          const QString &stickMode = {});
/// 押している間を検出できる入力か。Hypershiftのボタンにできるのは、こういう入力だけ。
/// ホイールの回転、スティックの方向、押下と解放が同時に届くボタンは検出できない。
bool controlCanBeHeld(const ControlSpec &ctrl);

const QList<KeyToken> &knownKeyTokens();
const KeyToken *findKeyByToken(const QString &token);
const KeyToken *findKeyByQtKey(int qtKey);
/// テンキーのキー。qtKeyは、Qt::KeypadModifierと一緒に届いたQtのキー。なければnullptr。
const KeyToken *findKeypadKeyByQtKey(int qtKey);
/// evdevのコードからキーを探す。一覧になければnullptr。
const KeyToken *findKeyByEvdevCode(uint32_t evdevCode);
/// 割り当てに使える修飾キーの名前。押す順と表示の順に並ぶ。"Ctrl"などは左側、"RCtrl"などは右側のキー。
const QStringList &knownModifiers();
uint32_t modifierTokenToEvdev(const QString &modifier);

} // namespace omapse
