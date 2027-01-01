#include "devices.h"

#include <Qt>
#include <linux/input-event-codes.h>

namespace omapse {

namespace {

bool matchesStickMode(const QString &filter, const QString &activeMode) {
    if (filter.isEmpty())
        return true;
    const QString mode = activeMode.isEmpty() ? QString("4way") : activeMode;
    for (const QString &part : filter.split(',', Qt::SkipEmptyParts)) {
        if (part == mode)
            return true;
    }
    return false;
}

DeviceSpec makeTartarusV2Pro() {
    DeviceSpec spec;
    spec.id = "tartarus-v2-pro";
    spec.name = "Razer Tartarus V2 Pro";
    spec.kind = "keypad";
    spec.vendorId = 0x1532;
    spec.productIds = {0x02eb};
    spec.nameMatches = {"tartarus v2 pro"};
    spec.stickModes = {"4way", "8way", "analog"};
    spec.configInterface = 3;
    spec.reportInterface = 1;

    // 印字の番号01〜27の順。ドライバーモードでは、本体メモリの割り当てに関係なくこのキーが届く。
    struct Key {
        const char *label;
        uint32_t code;
    };
    const Key keys[27] = {
        {"`", KEY_GRAVE},        {"1", KEY_1},   {"2", KEY_2},     {"3", KEY_3},        {"4", KEY_4}, {"5", KEY_5},
        {"Tab", KEY_TAB},        {"Q", KEY_Q},   {"W", KEY_W},     {"E", KEY_E},        {"R", KEY_R}, {"T", KEY_T},
        {"Caps", KEY_CAPSLOCK},  {"A", KEY_A},   {"S", KEY_S},     {"D", KEY_D},        {"F", KEY_F}, {"G", KEY_G},
        {"Shift", KEY_LEFTSHIFT}, {"Z", KEY_Z},  {"X", KEY_X},     {"C", KEY_C},        {"V", KEY_V},
        {"Ctrl", KEY_LEFTCTRL},  {"B", KEY_B},   {"I", KEY_I},     {"Space", KEY_SPACE},
    };
    // Synapseの図と同じ6列の並び。23番と27番は2列分の幅を持つ。
    const double colStart = 0.032;
    const double colStep = 0.1;
    const double keyW = 0.092;
    const double keyH = 0.125;
    int column = 0;
    int row = 0;
    for (int i = 0; i < 27; ++i) {
        const int span = (i == 22 || i == 26) ? 2 : 1;
        const QString number = QString("%1").arg(i + 1, 2, 10, QLatin1Char('0'));
        spec.controls.append({"k" + number, number, QString::fromLatin1(keys[i].label), "grid", keys[i].code, "", "",
                              colStart + column * colStep, 0.05 + row * 0.142, keyW + (span - 1) * colStep, keyH});
        column += span;
        if (column >= 6) {
            column = 0;
            ++row;
        }
    }

    // スティックの横の3ボタンと、スティックの押し込み。通知でしか届かないので、割り当てがなければ何も出さない。
    spec.controls.append({"thumb_1", "Thumb 1", "—", "thumb", kCodeVendorButton + 0x01, "", "", 0.672, 0.06, 0.092, 0.115});
    spec.controls.append({"thumb_2", "Thumb 2", "—", "thumb", kCodeVendorButton + 0x67, "", "", 0.776, 0.06, 0.092, 0.115});
    spec.controls.append({"thumb_3", "Thumb 3", "—", "thumb", kCodeVendorButton + 0x68, "", "", 0.880, 0.06, 0.092, 0.115});
    spec.controls.append({"stick_click", "Stick", "—", "thumb", kCodeVendorButton + 0x69, "", "", 0.776, 0.625, 0.092, 0.105});

    // スティックを倒す向き（4方向と8方向で使う上下左右）。
    spec.controls.append(
        {"dpad_up", "↑", "Up", "thumb", kCodeStickUp, "", "4way,8way", 0.776, 0.265, 0.092, 0.105, KEY_UP});
    spec.controls.append(
        {"dpad_left", "←", "Left", "thumb", kCodeStickLeft, "", "4way,8way", 0.672, 0.385, 0.092, 0.105, KEY_LEFT});
    spec.controls.append(
        {"dpad_right", "→", "Right", "thumb", kCodeStickRight, "", "4way,8way", 0.880, 0.385, 0.092, 0.105, KEY_RIGHT});
    spec.controls.append(
        {"dpad_down", "↓", "Down", "thumb", kCodeStickDown, "", "4way,8way", 0.776, 0.505, 0.092, 0.105, KEY_DOWN});

    // 8方向モードで加わる斜めの4方向。割り当てがなければ、隣り合う上下左右2つの割り当てを使う。
    spec.controls.append({"dpad_up_left", "↖", "↑+←", "thumb", kCodeStickUpLeft, "", "8way", 0.672, 0.265, 0.092, 0.105});
    spec.controls.append({"dpad_up_right", "↗", "↑+→", "thumb", kCodeStickUpRight, "", "8way", 0.880, 0.265, 0.092, 0.105});
    spec.controls.append(
        {"dpad_down_left", "↙", "↓+←", "thumb", kCodeStickDownLeft, "", "8way", 0.672, 0.505, 0.092, 0.105});
    spec.controls.append(
        {"dpad_down_right", "↘", "↓+→", "thumb", kCodeStickDownRight, "", "8way", 0.880, 0.505, 0.092, 0.105});

    // アナログモードでは、スティックは機器自身のゲームパッドとしてそのまま届く。
    spec.controls.append(
        {"stick_analog", "Analog Stick", "Left Stick", "analog", kCodeStickAnalog, "", "analog", 0.672, 0.265, 0.300, 0.345});

    return spec;
}

DeviceSpec makeViperV3Pro() {
    DeviceSpec spec;
    spec.id = "viper-v3-pro";
    spec.name = "Razer Viper V3 Pro";
    spec.kind = "mouse";
    spec.vendorId = 0x1532;
    // 製品ID 00c1: Viper V3 Pro（無線）、00c0: Viper V3 Pro（有線）、00b8: Viper V3 HyperSpeed。
    spec.productIds = {0x00c1, 0x00c0, 0x00b8};
    spec.receiverProductIds = {0x00c1, 0x00b8};
    spec.nameMatches = {"viper v3 pro", "viper v3 hyperspeed", "viper v3"};
    spec.configInterface = 0;
    spec.reportInterface = 1;
    // Viper V3 HyperSpeedのセンサーの上限に合わせる。
    spec.dpiMax = 30000;

    // マウスの輪郭の上に並べる、上面のボタン。
    spec.controls.append({"left", "Left Click", "Left Click", "top", BTN_LEFT, "", "", 0.26, 0.10, 0.17, 0.25});
    spec.controls.append({"right", "Right Click", "Right Click", "top", BTN_RIGHT, "", "", 0.57, 0.10, 0.17, 0.25});

    spec.controls.append({"scroll_up", "W-Up", "Wheel ↑", "wheel", kCodeScrollUp, "", "", 0.445, 0.08, 0.11, 0.09});
    spec.controls.append({"middle", "Wheel", "Middle", "wheel", BTN_MIDDLE, "", "", 0.445, 0.19, 0.11, 0.10});
    spec.controls.append({"scroll_down", "W-Dn", "Wheel ↓", "wheel", kCodeScrollDown, "", "", 0.445, 0.31, 0.11, 0.09});

    // 左側面の親指ボタン。
    spec.controls.append({"side_front", "Side Front", "Forward", "side", BTN_EXTRA, "", "", 0.06, 0.36, 0.17, 0.15});
    spec.controls.append({"side_back", "Side Back", "Back", "side", BTN_SIDE, "", "", 0.06, 0.54, 0.17, 0.15});

    // 底面のボタン。ドライバーモードでは通知でしか届かない。通常モードと同じく、既定でDPIのステージを切り替える。
    spec.controls.append(
        {"dpi", "Bottom", "Next DPI", "top", kCodeVendorButton + 0x52, "", "", 0.43, 0.72, 0.14, 0.12, kCodeDpiNext});
    // 底面のボタンは、押下と解放の通知が同時に届く。
    spec.controls.last().tapOnly = true;

    return spec;
}

DeviceSpec makeNagaV3Pro() {
    DeviceSpec spec;
    spec.id = "naga-v3-pro";
    spec.name = "Razer Naga V3 Pro";
    spec.kind = "mouse";
    spec.vendorId = 0x1532;
    // 製品ID 00e8/00e7: Naga V3 Pro、00a8/00a7: Naga V2 Pro。
    spec.productIds = {0x00e8, 0x00e7, 0x00a8, 0x00a7};
    spec.receiverProductIds = {0x00e8, 0x00a8};
    spec.nameMatches = {"naga v3 pro", "naga v2 pro", "naga pro"};
    spec.sidePlates = {"2", "6", "12"};
    spec.configInterface = 0;
    spec.reportInterface = 1;
    spec.rawMouseInterface = 0;
    spec.dpiMax = 30000;

    // 図の左半分に上面を置く。
    spec.controls.append({"left", "Left", "Left", "top", BTN_LEFT, "", "", 0.085, 0.11, 0.105, 0.24});
    spec.controls.append({"right", "Right", "Right", "top", BTN_RIGHT, "", "", 0.300, 0.11, 0.105, 0.24});

    spec.controls.append({"scroll_up", "W-Up", "↑", "wheel", kCodeScrollUp, "", "", 0.198, 0.07, 0.094, 0.085});
    spec.controls.append({"middle", "Wheel", "Mid", "wheel", BTN_MIDDLE, "", "", 0.198, 0.175, 0.094, 0.095});
    spec.controls.append({"scroll_down", "W-Dn", "↓", "wheel", kCodeScrollDown, "", "", 0.198, 0.29, 0.094, 0.085});

    // ここから下は、ドライバーモードでは通常の入力として届かないボタン。割り当てがなければ何も出さない。
    spec.controls.append({"tilt_left", "Tilt L", "—", "wheel", kCodeTiltLeft, "", "", 0.125, 0.40, 0.115, 0.095});
    spec.controls.append({"tilt_right", "Tilt R", "—", "wheel", kCodeTiltRight, "", "", 0.250, 0.40, 0.115, 0.095});

    // ホイールの後ろに並ぶ2個。
    spec.controls.append({"top_1", "Top 1", "—", "top", kCodeVendorButton + 0x54, "", "", 0.180, 0.53, 0.130, 0.10});
    spec.controls.append({"top_2", "Top 2", "—", "top", kCodeVendorButton + 0xd2, "", "", 0.180, 0.66, 0.130, 0.10});
    // 左ボタンの外側の縁に並ぶ2個。通常モードと同じく、既定でDPIのステージを上げ下げする。
    spec.controls.append({"edge_1", "Edge 1", "DPI +", "top", kCodeVendorButton + 0x20, "", "", 0.005, 0.11, 0.072,
                          0.115, kCodeDpiUp});
    spec.controls.append({"edge_2", "Edge 2", "DPI −", "top", kCodeVendorButton + 0x21, "", "", 0.005, 0.235, 0.072,
                          0.115, kCodeDpiDown});
    // 右側面と底面。
    // 右側面のボタンは、工場出荷時の本体でもHypershift。
    spec.controls.append({"right_side", "R-Side", "Hypershift", "top", kCodeVendorButton + 0x59, "", "", 0.413, 0.17,
                          0.072, 0.13, kCodeHypershift});
    spec.controls.append({"bottom", "Bottom", "—", "top", kCodeVendorButton + 0x50, "", "", 0.180, 0.80, 0.130, 0.10});

    // サイドプレート: 2ボタン（図の右半分）。
    spec.controls.append({"p2_front", "Side 1", "Forward", "side", BTN_EXTRA, "2", "", 0.56, 0.30, 0.34, 0.18});
    spec.controls.append({"p2_back", "Side 2", "Back", "side", BTN_SIDE, "2", "", 0.56, 0.52, 0.34, 0.18});

    // サイドプレート: 6ボタン（2段 × 3列）。マウスの前側を左にして、番号は上の段を前から後ろへ、
    // 下の段を後ろから前へと一周する。
    const uint32_t p6Codes[6] = {KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6};
    for (int i = 0; i < 6; ++i) {
        const int row = i / 3;
        const int col = row == 0 ? i : 5 - i;
        spec.controls.append({QString("p6_%1").arg(i + 1), QString("S%1").arg(i + 1), QString::number(i + 1), "side",
                              p6Codes[i], "6", "", 0.52 + col * 0.145, 0.28 + row * 0.22, 0.13, 0.19});
    }

    // サイドプレート: 12ボタン。実機と同じく、マウスの前側を左にした4列 × 3段で、
    // 番号は前の列から順に、各列を下から上へ振る。
    const uint32_t p12Codes[12] = {KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6,
                                   KEY_7, KEY_8, KEY_9, KEY_0, KEY_MINUS, KEY_EQUAL};
    const char *p12Defaults[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "="};
    for (int i = 0; i < 12; ++i) {
        const int col = i / 3;
        const int row = 2 - i % 3;
        spec.controls.append({QString("p12_%1").arg(i + 1), QString::number(i + 1), QString::fromLatin1(p12Defaults[i]),
                              "side", p12Codes[i], "12", "", 0.513 + col * 0.111, 0.25 + row * 0.19, 0.10, 0.165});
    }

    return spec;
}

DeviceSpec makeBlackWidowV4_75() {
    DeviceSpec spec;
    spec.id = "blackwidow-v4-75";
    spec.name = "Razer BlackWidow V4 75%";
    spec.kind = "keyboard";
    spec.vendorId = 0x1532;
    spec.productIds = {0x02a5};
    spec.nameMatches = {"blackwidow v4 75%"};
    spec.configInterface = 3;
    spec.reportInterface = 1;

    // 日本語配列の個体で測った、スイッチの並び。幅はキー1個分を1とする。codeが0の要素は、その幅の隙間。
    // ドライバーモードでは、本体メモリの割り当てに関係なくこのキーが届く。
    struct Key {
        const char *id;
        const char *label;
        uint32_t code;
        double width;
        uint32_t defaultOutput;
        uint32_t hypershiftOutput; // 通常モードの本体が、Fnとの組み合わせで出すキー
        const char *defaultLabel = nullptr; // 既定の動作の表示。nullptrならlabelと同じ
    };
    const QList<QList<Key>> rows = {
        // ローラー。マウスのホイールとして届く。本体が音量キーを送るのは通常モードだけなので、既定で同じキーを出す。
        {{"", "", 0, 14, 0, 0},
         {"roller_down", "Roller Down", kCodeScrollDown, 1, KEY_VOLUMEDOWN, 0, "Vol −"},
         {"roller_up", "Roller Up", kCodeScrollUp, 1, KEY_VOLUMEUP, 0, "Vol +"}},
        // ファンクションキーの段と、通知で届く丸ボタン2個。丸ボタンも、通常モードと同じキーを既定で出す。
        {{"key_esc", "Esc", KEY_ESC, 1, 0, 0},
         {"", "", 0, 0.25, 0, 0},
         {"key_f1", "F1", KEY_F1, 1, 0, 0},
         {"key_f2", "F2", KEY_F2, 1, 0, 0},
         {"key_f3", "F3", KEY_F3, 1, 0, 0},
         {"key_f4", "F4", KEY_F4, 1, 0, 0},
         {"", "", 0, 0.25, 0, 0},
         {"key_f5", "F5", KEY_F5, 1, 0, 0},
         {"key_f6", "F6", KEY_F6, 1, 0, 0},
         {"key_f7", "F7", KEY_F7, 1, 0, 0},
         {"key_f8", "F8", KEY_F8, 1, 0, 0},
         {"", "", 0, 0.25, 0, 0},
         {"key_f9", "F9", KEY_F9, 1, 0, 0},
         {"key_f10", "F10", KEY_F10, 1, 0, 0},
         {"key_f11", "F11", KEY_F11, 1, 0, 0},
         {"key_f12", "F12", KEY_F12, 1, 0, 0},
         {"", "", 0, 0.25, 0, 0},
         {"media_left", "Left Button", kCodeVendorButton + 0x55, 1, KEY_PLAYPAUSE, 0, "Play"},
         {"media_right", "Right Button", kCodeVendorButton + 0x52, 1, KEY_MUTE, 0, "Mute"}},
        {{"key_grave", "半/全", KEY_GRAVE, 1, 0, 0},
         {"key_1", "1", KEY_1, 1, 0, 0},
         {"key_2", "2", KEY_2, 1, 0, 0},
         {"key_3", "3", KEY_3, 1, 0, 0},
         {"key_4", "4", KEY_4, 1, 0, 0},
         {"key_5", "5", KEY_5, 1, 0, 0},
         {"key_6", "6", KEY_6, 1, 0, 0},
         {"key_7", "7", KEY_7, 1, 0, 0},
         {"key_8", "8", KEY_8, 1, 0, 0},
         {"key_9", "9", KEY_9, 1, 0, 0},
         {"key_0", "0", KEY_0, 1, 0, 0},
         {"key_minus", "-", KEY_MINUS, 1, 0, 0},
         {"key_equal", "^", KEY_EQUAL, 1, 0, 0},
         {"key_yen", "¥", KEY_YEN, 1, 0, 0},
         {"key_backspace", "Bksp", KEY_BACKSPACE, 1, 0, 0},
         {"key_delete", "Del", KEY_DELETE, 1, 0, KEY_SLEEP}},
        {{"key_tab", "Tab", KEY_TAB, 1.5, 0, 0},
         {"key_q", "Q", KEY_Q, 1, 0, 0},
         {"key_w", "W", KEY_W, 1, 0, 0},
         {"key_e", "E", KEY_E, 1, 0, 0},
         {"key_r", "R", KEY_R, 1, 0, 0},
         {"key_t", "T", KEY_T, 1, 0, 0},
         {"key_y", "Y", KEY_Y, 1, 0, 0},
         {"key_u", "U", KEY_U, 1, 0, 0},
         {"key_i", "I", KEY_I, 1, 0, 0},
         {"key_o", "O", KEY_O, 1, 0, 0},
         {"key_p", "P", KEY_P, 1, 0, KEY_SYSRQ},
         {"key_leftbrace", "@", KEY_LEFTBRACE, 1, 0, 0},
         {"key_rightbrace", "[", KEY_RIGHTBRACE, 1, 0, 0},
         // Enterは下の段にまたがる。別に置く。
         {"", "", 0, 1.5, 0, 0},
         {"key_pageup", "PgUp", KEY_PAGEUP, 1, 0, KEY_HOME}},
        {{"key_capslock", "Caps", KEY_CAPSLOCK, 1.75, 0, 0},
         {"key_a", "A", KEY_A, 1, 0, 0},
         {"key_s", "S", KEY_S, 1, 0, 0},
         {"key_d", "D", KEY_D, 1, 0, 0},
         {"key_f", "F", KEY_F, 1, 0, 0},
         {"key_g", "G", KEY_G, 1, 0, 0},
         {"key_h", "H", KEY_H, 1, 0, 0},
         {"key_j", "J", KEY_J, 1, 0, 0},
         {"key_k", "K", KEY_K, 1, 0, 0},
         {"key_l", "L", KEY_L, 1, 0, 0},
         {"key_semicolon", ";", KEY_SEMICOLON, 1, 0, 0},
         {"key_apostrophe", ":", KEY_APOSTROPHE, 1, 0, 0},
         {"key_backslash", "]", KEY_BACKSLASH, 1, 0, 0},
         {"", "", 0, 1.25, 0, 0},
         {"key_pagedown", "PgDn", KEY_PAGEDOWN, 1, 0, KEY_END}},
        {{"key_leftshift", "Shift", KEY_LEFTSHIFT, 2, 0, 0},
         {"key_z", "Z", KEY_Z, 1, 0, 0},
         {"key_x", "X", KEY_X, 1, 0, 0},
         {"key_c", "C", KEY_C, 1, 0, 0},
         {"key_v", "V", KEY_V, 1, 0, 0},
         {"key_b", "B", KEY_B, 1, 0, 0},
         {"key_n", "N", KEY_N, 1, 0, 0},
         {"key_m", "M", KEY_M, 1, 0, 0},
         {"key_comma", ",", KEY_COMMA, 1, 0, 0},
         {"key_dot", ".", KEY_DOT, 1, 0, 0},
         {"key_slash", "/", KEY_SLASH, 1, 0, 0},
         {"key_ro", "\\", KEY_RO, 1, 0, 0},
         {"key_rightshift", "Shift", KEY_RIGHTSHIFT, 1, 0, 0},
         {"key_up", "↑", KEY_UP, 1, 0, 0},
         {"key_insert", "Ins", KEY_INSERT, 1, 0, KEY_NUMLOCK}},
        // Fnは通知でしか届かない。通常モードの本体と同じく、既定でHypershiftにする。
        {{"key_leftctrl", "Ctrl", KEY_LEFTCTRL, 1.25, 0, 0},
         {"key_leftmeta", "Super", KEY_LEFTMETA, 1.25, 0, 0},
         {"key_leftalt", "Alt", KEY_LEFTALT, 1.25, 0, 0},
         {"key_muhenkan", "無変換", KEY_MUHENKAN, 1, 0, 0},
         {"key_space", "Space", KEY_SPACE, 3.25, 0, 0},
         {"key_henkan", "変換", KEY_HENKAN, 1, 0, 0},
         {"key_katakanahiragana", "かな", KEY_KATAKANAHIRAGANA, 1, 0, 0},
         {"key_rightalt", "Alt", KEY_RIGHTALT, 1, 0, 0},
         {"fn", "Fn", kCodeVendorButton + 0x01, 1, kCodeHypershift, 0, "Hypershift"},
         {"key_rightctrl", "Ctrl", KEY_RIGHTCTRL, 1, 0, 0},
         {"key_left", "←", KEY_LEFT, 1, 0, 0},
         {"key_down", "↓", KEY_DOWN, 1, 0, 0},
         {"key_right", "→", KEY_RIGHT, 1, 0, 0}},
    };

    // 図は横16個分、縦8.1個分。段の上端は、ローラーの段とファンクションキーの段の後ろに隙間を空ける。
    const double unitW = 0.06;
    const double unitH = 1.0 / 8.1;
    const double left = 0.02;
    const double rowTops[7] = {0.35, 1.45, 2.75, 3.75, 4.75, 5.75, 6.75};
    const double gapW = 0.005;
    const double gapH = 0.012;
    for (int row = 0; row < rows.size(); ++row) {
        double column = 0;
        for (const Key &key : rows[row]) {
            if (key.code != 0) {
                spec.controls.append({QString::fromLatin1(key.id), QString::fromUtf8(key.label),
                                      QString::fromUtf8(key.defaultLabel ? key.defaultLabel : key.label), "grid", key.code,
                                      "", "", left + column * unitW, rowTops[row] * unitH, key.width * unitW - gapW,
                                      unitH - gapH, key.defaultOutput, key.hypershiftOutput});
            }
            column += key.width;
        }
    }
    // 2段にまたがるEnter。
    spec.controls.append({"key_enter", "Enter", "Enter", "grid", KEY_ENTER, "", "", left + 13.75 * unitW,
                          rowTops[3] * unitH, 1.25 * unitW - gapW, 2 * unitH - gapH});

    return spec;
}

} // namespace

const QList<DeviceSpec> &supportedDevices() {
    static const QList<DeviceSpec> devices{makeTartarusV2Pro(), makeViperV3Pro(), makeNagaV3Pro(),
                                           makeBlackWidowV4_75()};
    return devices;
}

const DeviceSpec *findDeviceSpec(const QString &deviceId) {
    for (const auto &dev : supportedDevices()) {
        if (dev.id == deviceId)
            return &dev;
    }
    return nullptr;
}

const DeviceSpec *matchHardwareDevice(uint16_t vendorId, uint16_t productId, const QString &name) {
    if (vendorId != 0x1532)
        return nullptr;
    for (const auto &dev : supportedDevices()) {
        if (dev.productIds.contains(productId))
            return &dev;
    }
    const QString lower = name.toLower();
    for (const auto &dev : supportedDevices()) {
        for (const auto &needle : dev.nameMatches) {
            if (lower.contains(needle))
                return &dev;
        }
    }
    return nullptr;
}

QList<ControlSpec> controlsForVariant(const DeviceSpec &spec, const QString &sidePlate, const QString &stickMode) {
    QList<ControlSpec> out;
    for (const auto &ctrl : spec.controls) {
        if ((ctrl.plate.isEmpty() || ctrl.plate == sidePlate) && matchesStickMode(ctrl.stickMode, stickMode))
            out.append(ctrl);
    }
    return out;
}

const ControlSpec *findControl(const DeviceSpec &spec, const QString &controlId) {
    for (const auto &ctrl : spec.controls) {
        if (ctrl.id == controlId)
            return &ctrl;
    }
    return nullptr;
}

const ControlSpec *findControlByEvdevCode(const DeviceSpec &spec, const QString &sidePlate, uint32_t code,
                                          const QString &stickMode) {
    for (const auto &ctrl : spec.controls) {
        if ((ctrl.plate.isEmpty() || ctrl.plate == sidePlate) && matchesStickMode(ctrl.stickMode, stickMode)
            && ctrl.evdevCode == code)
            return &ctrl;
    }
    return nullptr;
}

bool controlCanBeHeld(const ControlSpec &ctrl) {
    const bool wheel = ctrl.evdevCode == kCodeScrollUp || ctrl.evdevCode == kCodeScrollDown;
    const bool stick = ctrl.evdevCode >= kCodeStickUp && ctrl.evdevCode <= kCodeStickAnalog;
    return !ctrl.tapOnly && !wheel && !stick;
}

const QList<KeyToken> &knownKeyTokens() {
    static const QList<KeyToken> tokens = [] {
        QList<KeyToken> list;
        auto add = [&](const char *tok, const char *lbl, uint32_t code, int qtKey) {
            list.append({QString::fromLatin1(tok), QString::fromLatin1(lbl), code, qtKey});
        };

        const struct {
            const char *tok;
            const char *lbl;
            uint32_t code;
            int qt;
        } letters[] = {
            {"KEY_A", "A", KEY_A, Qt::Key_A}, {"KEY_B", "B", KEY_B, Qt::Key_B}, {"KEY_C", "C", KEY_C, Qt::Key_C},
            {"KEY_D", "D", KEY_D, Qt::Key_D}, {"KEY_E", "E", KEY_E, Qt::Key_E}, {"KEY_F", "F", KEY_F, Qt::Key_F},
            {"KEY_G", "G", KEY_G, Qt::Key_G}, {"KEY_H", "H", KEY_H, Qt::Key_H}, {"KEY_I", "I", KEY_I, Qt::Key_I},
            {"KEY_J", "J", KEY_J, Qt::Key_J}, {"KEY_K", "K", KEY_K, Qt::Key_K}, {"KEY_L", "L", KEY_L, Qt::Key_L},
            {"KEY_M", "M", KEY_M, Qt::Key_M}, {"KEY_N", "N", KEY_N, Qt::Key_N}, {"KEY_O", "O", KEY_O, Qt::Key_O},
            {"KEY_P", "P", KEY_P, Qt::Key_P}, {"KEY_Q", "Q", KEY_Q, Qt::Key_Q}, {"KEY_R", "R", KEY_R, Qt::Key_R},
            {"KEY_S", "S", KEY_S, Qt::Key_S}, {"KEY_T", "T", KEY_T, Qt::Key_T}, {"KEY_U", "U", KEY_U, Qt::Key_U},
            {"KEY_V", "V", KEY_V, Qt::Key_V}, {"KEY_W", "W", KEY_W, Qt::Key_W}, {"KEY_X", "X", KEY_X, Qt::Key_X},
            {"KEY_Y", "Y", KEY_Y, Qt::Key_Y}, {"KEY_Z", "Z", KEY_Z, Qt::Key_Z},
        };
        for (const auto &k : letters)
            add(k.tok, k.lbl, k.code, k.qt);

        add("KEY_1", "1", KEY_1, Qt::Key_1);
        add("KEY_2", "2", KEY_2, Qt::Key_2);
        add("KEY_3", "3", KEY_3, Qt::Key_3);
        add("KEY_4", "4", KEY_4, Qt::Key_4);
        add("KEY_5", "5", KEY_5, Qt::Key_5);
        add("KEY_6", "6", KEY_6, Qt::Key_6);
        add("KEY_7", "7", KEY_7, Qt::Key_7);
        add("KEY_8", "8", KEY_8, Qt::Key_8);
        add("KEY_9", "9", KEY_9, Qt::Key_9);
        add("KEY_0", "0", KEY_0, Qt::Key_0);
        add("KEY_MINUS", "-", KEY_MINUS, Qt::Key_Minus);
        add("KEY_EQUAL", "=", KEY_EQUAL, Qt::Key_Equal);
        add("KEY_GRAVE", "`", KEY_GRAVE, Qt::Key_QuoteLeft);
        add("KEY_LEFTBRACE", "[", KEY_LEFTBRACE, Qt::Key_BracketLeft);
        add("KEY_RIGHTBRACE", "]", KEY_RIGHTBRACE, Qt::Key_BracketRight);
        add("KEY_SEMICOLON", ";", KEY_SEMICOLON, Qt::Key_Semicolon);
        add("KEY_APOSTROPHE", "'", KEY_APOSTROPHE, Qt::Key_Apostrophe);
        add("KEY_COMMA", ",", KEY_COMMA, Qt::Key_Comma);
        add("KEY_DOT", ".", KEY_DOT, Qt::Key_Period);
        add("KEY_SLASH", "/", KEY_SLASH, Qt::Key_Slash);
        add("KEY_BACKSLASH", "\\", KEY_BACKSLASH, Qt::Key_Backslash);
        // 日本語配列にあるキー。
        add("KEY_YEN", "Yen", KEY_YEN, 0);
        add("KEY_RO", "Ro", KEY_RO, 0);
        // ここまでが文字を出すキー。
        for (auto &token : list)
            token.character = true;

        const uint32_t fCodes[24] = {
            KEY_F1,  KEY_F2,  KEY_F3,  KEY_F4,  KEY_F5,  KEY_F6,  KEY_F7,  KEY_F8,
            KEY_F9,  KEY_F10, KEY_F11, KEY_F12, KEY_F13, KEY_F14, KEY_F15, KEY_F16,
            KEY_F17, KEY_F18, KEY_F19, KEY_F20, KEY_F21, KEY_F22, KEY_F23, KEY_F24,
        };
        for (int i = 0; i < 24; ++i) {
            list.append({QString("KEY_F%1").arg(i + 1), QString("F%1").arg(i + 1), fCodes[i], Qt::Key_F1 + i});
        }

        add("KEY_ESC", "Esc", KEY_ESC, Qt::Key_Escape);
        add("KEY_TAB", "Tab", KEY_TAB, Qt::Key_Tab);
        add("KEY_ENTER", "Enter", KEY_ENTER, Qt::Key_Return);
        add("KEY_SPACE", "Space", KEY_SPACE, Qt::Key_Space);
        add("KEY_BACKSPACE", "Backspace", KEY_BACKSPACE, Qt::Key_Backspace);
        add("KEY_DELETE", "Delete", KEY_DELETE, Qt::Key_Delete);
        add("KEY_INSERT", "Insert", KEY_INSERT, Qt::Key_Insert);
        add("KEY_HOME", "Home", KEY_HOME, Qt::Key_Home);
        add("KEY_END", "End", KEY_END, Qt::Key_End);
        add("KEY_PAGEUP", "Page Up", KEY_PAGEUP, Qt::Key_PageUp);
        add("KEY_PAGEDOWN", "Page Down", KEY_PAGEDOWN, Qt::Key_PageDown);
        add("KEY_UP", "Up", KEY_UP, Qt::Key_Up);
        add("KEY_DOWN", "Down", KEY_DOWN, Qt::Key_Down);
        add("KEY_LEFT", "Left", KEY_LEFT, Qt::Key_Left);
        add("KEY_RIGHT", "Right", KEY_RIGHT, Qt::Key_Right);
        add("KEY_CAPSLOCK", "Caps Lock", KEY_CAPSLOCK, Qt::Key_CapsLock);
        add("KEY_LEFTCTRL", "Left Ctrl", KEY_LEFTCTRL, Qt::Key_Control);
        add("KEY_LEFTSHIFT", "Left Shift", KEY_LEFTSHIFT, Qt::Key_Shift);
        add("KEY_LEFTALT", "Left Alt", KEY_LEFTALT, Qt::Key_Alt);
        add("KEY_LEFTMETA", "Super", KEY_LEFTMETA, Qt::Key_Meta);
        // 左右を区別できないので、右側の修飾キーは一覧から選ぶ。
        add("KEY_RIGHTCTRL", "Right Ctrl", KEY_RIGHTCTRL, 0);
        add("KEY_RIGHTSHIFT", "Right Shift", KEY_RIGHTSHIFT, 0);
        add("KEY_RIGHTALT", "Right Alt", KEY_RIGHTALT, 0);
        add("KEY_RIGHTMETA", "Right Super", KEY_RIGHTMETA, 0);
        add("KEY_COMPOSE", "Menu", KEY_COMPOSE, Qt::Key_Menu);
        add("KEY_SYSRQ", "Print Screen", KEY_SYSRQ, Qt::Key_Print);
        add("KEY_SCROLLLOCK", "Scroll Lock", KEY_SCROLLLOCK, Qt::Key_ScrollLock);
        add("KEY_PAUSE", "Pause", KEY_PAUSE, Qt::Key_Pause);
        add("KEY_NUMLOCK", "Num Lock", KEY_NUMLOCK, Qt::Key_NumLock);
        // テンキー。同じ文字のキーと区別するので、Qtのキーからは findKeypadKeyByQtKey で探す。
        add("KEY_KP0", "Num 0", KEY_KP0, 0);
        add("KEY_KP1", "Num 1", KEY_KP1, 0);
        add("KEY_KP2", "Num 2", KEY_KP2, 0);
        add("KEY_KP3", "Num 3", KEY_KP3, 0);
        add("KEY_KP4", "Num 4", KEY_KP4, 0);
        add("KEY_KP5", "Num 5", KEY_KP5, 0);
        add("KEY_KP6", "Num 6", KEY_KP6, 0);
        add("KEY_KP7", "Num 7", KEY_KP7, 0);
        add("KEY_KP8", "Num 8", KEY_KP8, 0);
        add("KEY_KP9", "Num 9", KEY_KP9, 0);
        add("KEY_KPDOT", "Num .", KEY_KPDOT, 0);
        add("KEY_KPENTER", "Num Enter", KEY_KPENTER, 0);
        add("KEY_KPPLUS", "Num +", KEY_KPPLUS, 0);
        add("KEY_KPMINUS", "Num -", KEY_KPMINUS, 0);
        add("KEY_KPASTERISK", "Num *", KEY_KPASTERISK, 0);
        add("KEY_KPSLASH", "Num /", KEY_KPSLASH, 0);
        add("KEY_SLEEP", "Sleep", KEY_SLEEP, Qt::Key_Sleep);
        // 日本語配列のキー。
        add("KEY_MUHENKAN", "Muhenkan", KEY_MUHENKAN, Qt::Key_Muhenkan);
        add("KEY_HENKAN", "Henkan", KEY_HENKAN, Qt::Key_Henkan);
        add("KEY_KATAKANAHIRAGANA", "Kana", KEY_KATAKANAHIRAGANA, Qt::Key_Hiragana_Katakana);

        add("BTN_LEFT", "Mouse Left", BTN_LEFT, 0);
        add("BTN_RIGHT", "Mouse Right", BTN_RIGHT, 0);
        add("BTN_MIDDLE", "Mouse Middle", BTN_MIDDLE, 0);
        add("BTN_SIDE", "Mouse Back", BTN_SIDE, 0);
        add("BTN_EXTRA", "Mouse Forward", BTN_EXTRA, 0);

        add("KEY_MUTE", "Mute", KEY_MUTE, Qt::Key_VolumeMute);
        add("KEY_VOLUMEDOWN", "Volume Down", KEY_VOLUMEDOWN, Qt::Key_VolumeDown);
        add("KEY_VOLUMEUP", "Volume Up", KEY_VOLUMEUP, Qt::Key_VolumeUp);
        add("KEY_PLAYPAUSE", "Play/Pause", KEY_PLAYPAUSE, Qt::Key_MediaTogglePlayPause);
        add("KEY_NEXTSONG", "Next Track", KEY_NEXTSONG, Qt::Key_MediaNext);
        add("KEY_PREVIOUSSONG", "Prev Track", KEY_PREVIOUSSONG, Qt::Key_MediaPrevious);

        add("DPI_NEXT", "Next DPI", kCodeDpiNext, 0);
        add("DPI_UP", "DPI +", kCodeDpiUp, 0);
        add("DPI_DOWN", "DPI −", kCodeDpiDown, 0);
        add("HYPERSHIFT", "Hypershift", kCodeHypershift, 0);

        return list;
    }();
    return tokens;
}

const KeyToken *findKeyByToken(const QString &token) {
    for (const auto &k : knownKeyTokens()) {
        if (k.token == token)
            return &k;
    }
    return nullptr;
}

const KeyToken *findKeyByQtKey(int qtKey) {
    if (qtKey == 0)
        return nullptr;
    if (qtKey == Qt::Key_Enter)
        qtKey = Qt::Key_Return;
    if (qtKey == Qt::Key_Backtab)
        qtKey = Qt::Key_Tab;
    for (const auto &k : knownKeyTokens()) {
        if (k.qtKey == qtKey)
            return &k;
    }
    return nullptr;
}

const KeyToken *findKeypadKeyByQtKey(int qtKey) {
    switch (qtKey) {
    case Qt::Key_0: return findKeyByToken("KEY_KP0");
    case Qt::Key_1: return findKeyByToken("KEY_KP1");
    case Qt::Key_2: return findKeyByToken("KEY_KP2");
    case Qt::Key_3: return findKeyByToken("KEY_KP3");
    case Qt::Key_4: return findKeyByToken("KEY_KP4");
    case Qt::Key_5: return findKeyByToken("KEY_KP5");
    case Qt::Key_6: return findKeyByToken("KEY_KP6");
    case Qt::Key_7: return findKeyByToken("KEY_KP7");
    case Qt::Key_8: return findKeyByToken("KEY_KP8");
    case Qt::Key_9: return findKeyByToken("KEY_KP9");
    case Qt::Key_Period: return findKeyByToken("KEY_KPDOT");
    case Qt::Key_Enter: return findKeyByToken("KEY_KPENTER");
    case Qt::Key_Plus: return findKeyByToken("KEY_KPPLUS");
    case Qt::Key_Minus: return findKeyByToken("KEY_KPMINUS");
    case Qt::Key_Asterisk: return findKeyByToken("KEY_KPASTERISK");
    case Qt::Key_Slash: return findKeyByToken("KEY_KPSLASH");
    default: return nullptr;
    }
}

const KeyToken *findKeyByEvdevCode(uint32_t evdevCode) {
    for (const auto &k : knownKeyTokens()) {
        if (k.evdevCode == evdevCode)
            return &k;
    }
    return nullptr;
}

const QStringList &knownModifiers() {
    static const QStringList modifiers{"Ctrl", "Shift", "Alt", "Super", "RCtrl", "RShift", "RAlt", "RSuper"};
    return modifiers;
}

uint32_t modifierTokenToEvdev(const QString &modifier) {
    if (modifier == "Ctrl")
        return KEY_LEFTCTRL;
    if (modifier == "Shift")
        return KEY_LEFTSHIFT;
    if (modifier == "Alt")
        return KEY_LEFTALT;
    if (modifier == "Super")
        return KEY_LEFTMETA;
    if (modifier == "RCtrl")
        return KEY_RIGHTCTRL;
    if (modifier == "RShift")
        return KEY_RIGHTSHIFT;
    if (modifier == "RAlt")
        return KEY_RIGHTALT;
    if (modifier == "RSuper")
        return KEY_RIGHTMETA;
    return 0;
}

} // namespace omapse
