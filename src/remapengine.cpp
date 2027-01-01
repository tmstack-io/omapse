#include "remapengine.h"

#include <linux/input-event-codes.h>

namespace omapse {

namespace {

// スティックを倒したと見なす大きさと、戻したと見なす大きさ。境目で向きが揺れないよう差を付ける。
constexpr int64_t kStickEnter = 16384;
constexpr int64_t kStickLeave = 11469;

QList<uint16_t> resolveActionCodes(const BindingAction &action) {
    QList<uint16_t> codes;
    for (const QString &mod : knownModifiers()) {
        if (action.modifiers.contains(mod)) {
            if (const uint32_t code = modifierTokenToEvdev(mod); code != 0)
                codes.append(static_cast<uint16_t>(code));
        }
    }
    if (!action.key.isEmpty()) {
        if (const auto *tok = findKeyByToken(action.key); tok && tok->evdevCode <= 0xFFFF) {
            const auto mainCode = static_cast<uint16_t>(tok->evdevCode);
            if (!codes.contains(mainCode))
                codes.append(mainCode);
        }
    }
    return codes;
}

void appendSyn(QList<OutputEvent> &out) {
    out.append({EV_SYN, SYN_REPORT, 0});
}

void appendUnique(QList<uint16_t> &codes, const QList<uint16_t> &more) {
    for (uint16_t code : more) {
        if (!codes.contains(code))
            codes.append(code);
    }
}

} // namespace

RemapEngine::RemapEngine(const DeviceSpec *spec) : m_spec(spec) {}

void RemapEngine::setDevice(const DeviceSpec *spec) {
    m_spec = spec;
    m_held.clear();
    m_hypershiftHeld.clear();
    m_stickX = m_stickY = 0;
    m_stickSector.clear();
    m_stickHeldCodes.clear();
}

QList<OutputEvent> RemapEngine::setProfile(const Profile &profile, const QString &sidePlate) {
    QList<OutputEvent> cleanup;
    const bool widthChanged = profile.stickMode == "4way" && m_profile.diagonalWidth != profile.diagonalWidth;
    if (m_profile.stickMode != profile.stickMode || m_profile.analogStick != profile.analogStick
        || m_profile.stickRotated != profile.stickRotated)
        cleanup = resetStickState();
    m_profile = profile;
    m_sidePlate = sidePlate;
    if (widthChanged && !m_stickSector.isEmpty())
        return updateStickSector(nullptr);
    return cleanup;
}

// いまのレイヤーで、その入力に使う割り当て。Hypershiftを押している間は、Hypershiftレイヤーに割り当てがあればそれ。
BindingAction RemapEngine::activeBinding(const QString &controlId) const {
    if (hypershiftActive()) {
        const BindingAction shifted = m_profile.hypershiftBindings.value(controlId);
        if (shifted.kind != ActionKind::Default)
            return shifted;
    }
    return m_profile.bindings.value(controlId);
}

// Hypershiftを押している間、機器の定義にある組み合わせのキーを出す入力か。Hypershiftレイヤーの割り当てが優先する。
bool RemapEngine::usesBuiltInCombo(const ControlSpec &ctrl) const {
    return hypershiftActive() && ctrl.hypershiftOutput != 0
           && m_profile.hypershiftBindings.value(ctrl.id).kind == ActionKind::Default;
}

// その入力を押したときに出すキー。割り当てがなければ、機器の定義にある既定のキー。
QList<uint16_t> RemapEngine::resolveControlCodes(const QString &controlId) const {
    const ControlSpec *ctrl = m_spec ? findControl(*m_spec, controlId) : nullptr;
    if (ctrl && usesBuiltInCombo(*ctrl))
        return {static_cast<uint16_t>(ctrl->hypershiftOutput)};
    const BindingAction action = activeBinding(controlId);
    if (action.kind == ActionKind::Disabled)
        return {};
    if (action.kind == ActionKind::KeyCombo)
        return resolveActionCodes(action);
    if (ctrl && ctrl->defaultOutput != 0 && ctrl->defaultOutput <= 0xFFFF)
        return {static_cast<uint16_t>(ctrl->defaultOutput)};
    return {};
}

// その入力の動作が機器の設定を変えるもの（DPIの切り替え）なら、その動作。キーや無効、Hypershiftなら0。
uint32_t RemapEngine::deviceActionFor(const QString &controlId) const {
    const ControlSpec *ctrl = m_spec ? findControl(*m_spec, controlId) : nullptr;
    if (ctrl && usesBuiltInCombo(*ctrl))
        return 0;
    uint32_t code = 0;
    const BindingAction action = activeBinding(controlId);
    if (action.kind == ActionKind::KeyCombo) {
        const KeyToken *token = findKeyByToken(action.key);
        code = token ? token->evdevCode : 0;
    } else if (action.kind == ActionKind::Default) {
        code = ctrl ? ctrl->defaultOutput : 0;
    }
    return code > 0xFFFF && code != kCodeHypershift ? code : 0;
}

// いまの軸の値が指す向き。倒していなければ空。
QString RemapEngine::stickSector() const {
    const int64_t x = m_stickX;
    const int64_t y = m_stickY;
    const int64_t limit = m_stickSector.isEmpty() ? kStickEnter : kStickLeave;
    if (x * x + y * y < limit * limit)
        return {};

    const int64_t ax = x < 0 ? -x : x;
    const int64_t ay = y < 0 ? -y : y;
    const QString horizontal = x < 0 ? "dpad_left" : "dpad_right";
    const QString vertical = y < 0 ? "dpad_up" : "dpad_down";
    // 軸から斜めの端までの傾きはtan(45度 − 幅/2)。従来と同じく1万倍して比べる。
    const int width = m_profile.stickMode == "4way" ? m_profile.diagonalWidth : 45;
    const int slope = width == 15 ? 7673 : width == 30 ? 5774 : 4142;
    if (ay * 10000 < ax * slope)
        return horizontal;
    if (ax * 10000 < ay * slope)
        return vertical;
    return vertical + (x < 0 ? "_left" : "_right");
}

QList<uint16_t> RemapEngine::stickCodesFor(const QString &sector) const {
    if (sector.isEmpty())
        return {};
    const bool diagonal = sector.count('_') == 2;
    if (!diagonal || (m_profile.stickMode == "8way" && activeBinding(sector).kind != ActionKind::Default))
        return resolveControlCodes(sector);
    // 4方向の斜めと、8方向で割り当てのない斜めは、隣り合う上下左右2つの割り当てを使う。
    QList<uint16_t> codes;
    appendUnique(codes, resolveControlCodes(sector.startsWith("dpad_up") ? "dpad_up" : "dpad_down"));
    appendUnique(codes, resolveControlCodes(sector.endsWith("_left") ? "dpad_left" : "dpad_right"));
    return codes;
}

QList<OutputEvent> RemapEngine::processStickAxis(uint16_t absCode, int32_t value, QString *matchedControlId) {
    QList<OutputEvent> out;
    if (matchedControlId)
        matchedControlId->clear();
    if (!m_spec || m_spec->stickModes.isEmpty() || m_profile.stickMode == "analog")
        return out;

    const bool right = m_profile.analogStick == "right";
    if (absCode == (right ? ABS_RX : ABS_X))
        m_stickX = value;
    else if (absCode == (right ? ABS_RY : ABS_Y))
        m_stickY = value;
    else
        return out;

    return updateStickSector(matchedControlId);
}

QList<OutputEvent> RemapEngine::updateStickSector(QString *matchedControlId) {
    QList<OutputEvent> out;
    const QString next = stickSector();
    if (next == m_stickSector)
        return out;
    if (matchedControlId)
        *matchedControlId = next;

    // 今の向きに含まれなくなったキーを離してから、新しいキーを押す。
    const QList<uint16_t> desired = stickCodesFor(next);
    for (int i = m_stickHeldCodes.size() - 1; i >= 0; --i) {
        if (!desired.contains(m_stickHeldCodes[i]))
            out.append({EV_KEY, m_stickHeldCodes[i], 0});
    }
    for (uint16_t code : desired) {
        if (!m_stickHeldCodes.contains(code))
            out.append({EV_KEY, code, 1});
    }
    m_stickSector = next;
    m_stickHeldCodes = desired;
    if (!out.isEmpty())
        appendSyn(out);
    return out;
}

QList<OutputEvent> RemapEngine::resetStickState() {
    QList<OutputEvent> out;
    if (!m_stickHeldCodes.isEmpty()) {
        for (int i = m_stickHeldCodes.size() - 1; i >= 0; --i)
            out.append({EV_KEY, m_stickHeldCodes[i], 0});
        appendSyn(out);
        m_stickHeldCodes.clear();
    }
    m_stickSector.clear();
    m_stickX = m_stickY = 0;
    return out;
}

QList<OutputEvent> RemapEngine::processKey(uint32_t code, int32_t value, QString *matchedControlId,
                                           uint32_t *deviceAction) {
    QList<OutputEvent> out;
    if (deviceAction)
        *deviceAction = 0;

    const ControlSpec *ctrl = m_spec ? findControlByEvdevCode(*m_spec, m_sidePlate, code, m_profile.stickMode) : nullptr;
    if (matchedControlId)
        *matchedControlId = ctrl ? ctrl->id : QString();
    // 合成の入力はevdevのコードではないので、そのまま通すことはできない。
    const bool passThrough = code <= 0xFFFF;
    const auto evdevCode = static_cast<uint16_t>(code);

    // 離すときは、押したときに記録した変換をそのまま巻き戻す。押している途中で
    // プロファイルが切り替わっても、修飾キーやキーが押されたまま残らない。
    if (value == 0) {
        m_hypershiftHeld.remove(code);
        if (m_held.contains(code)) {
            const HeldTranslation held = m_held.take(code);
            if (held.swallowed)
                return out;
            for (int i = held.codes.size() - 1; i >= 0; --i)
                out.append({EV_KEY, held.codes[i], 0});
            appendSyn(out);
            return out;
        }
        if (passThrough) {
            out.append({EV_KEY, evdevCode, 0});
            appendSyn(out);
        }
        return out;
    }

    // キーの自動リピート: 変換中なら主キーだけをリピートし、
    // 入力を捨てているならリピートも捨てる。
    if (value == 2) {
        if (m_held.contains(code)) {
            const auto &held = m_held[code];
            if (held.swallowed || held.codes.isEmpty())
                return out;
            out.append({EV_KEY, held.codes.last(), 2});
            appendSyn(out);
            return out;
        }
        if (passThrough) {
            out.append({EV_KEY, evdevCode, 2});
            appendSyn(out);
        }
        return out;
    }

    // 押下（value == 1）。
    // Hypershiftのボタンは、キーを出さずにレイヤーを切り替える。どのレイヤーでも、標準レイヤーの割り当てで決まる。
    if (ctrl && m_profile.isHypershiftButton(*ctrl)) {
        m_held.insert(code, {true, {}});
        m_hypershiftHeld.insert(code);
        return out;
    }
    const bool bound = ctrl && (usesBuiltInCombo(*ctrl) || activeBinding(ctrl->id).kind != ActionKind::Default);
    // DPIの切り替えは、キーを出さずに呼び出し側へ知らせる。離すときには何もしない。
    if (const uint32_t action = ctrl ? deviceActionFor(ctrl->id) : 0) {
        m_held.insert(code, {true, {}});
        if (deviceAction)
            *deviceAction = action;
        return out;
    }
    if (bound || !passThrough) {
        const QList<uint16_t> codes = ctrl ? resolveControlCodes(ctrl->id) : QList<uint16_t>();
        if (codes.isEmpty()) {
            // 無効にした入力と、割り当てのない合成の入力は捨てる。割り当てたキーが解決できなければ、そのまま通す。
            const bool disabled = bound && activeBinding(ctrl->id).kind == ActionKind::Disabled;
            if (disabled || !passThrough) {
                m_held.insert(code, {true, {}});
                return out;
            }
        } else {
            m_held.insert(code, {false, codes});
            for (uint16_t c : codes)
                out.append({EV_KEY, c, 1});
            appendSyn(out);
            return out;
        }
    }

    // 既定ではそのまま通す。押したままの出力を離すときに漏れないよう、これも記録する。
    m_held.insert(code, {false, {evdevCode}});
    out.append({EV_KEY, evdevCode, 1});
    appendSyn(out);
    return out;
}

// ホイールの目盛りを、スクロールではなくキーや無効として扱うかどうか。
bool RemapEngine::wheelReplaced(const ControlSpec &ctrl) const {
    if (activeBinding(ctrl.id).kind == ActionKind::Disabled || deviceActionFor(ctrl.id) != 0)
        return true;
    return !resolveControlCodes(ctrl.id).isEmpty();
}

QList<OutputEvent> RemapEngine::processRel(uint16_t relCode, int32_t value, QString *matchedControlId,
                                           uint32_t *deviceAction) {
    QList<OutputEvent> out;
    if (matchedControlId)
        matchedControlId->clear();
    if (deviceAction)
        *deviceAction = 0;

    uint32_t syntheticCode = 0;
    if (relCode == REL_WHEEL && value > 0)
        syntheticCode = kCodeScrollUp;
    else if (relCode == REL_WHEEL && value < 0)
        syntheticCode = kCodeScrollDown;

    const ControlSpec *ctrl =
        (m_spec && syntheticCode != 0) ? findControlByEvdevCode(*m_spec, m_sidePlate, syntheticCode, m_profile.stickMode)
                                       : nullptr;
    if (matchedControlId && ctrl)
        *matchedControlId = ctrl->id;

    if (ctrl && wheelReplaced(*ctrl)) {
        if (const uint32_t action = deviceActionFor(ctrl->id)) {
            if (deviceAction)
                *deviceAction = action;
            return out;
        }
        const QList<uint16_t> codes = resolveControlCodes(ctrl->id);
        const int ticks = std::min(std::abs(value), 8);
        for (int t = 0; t < ticks && !codes.isEmpty(); ++t) {
            for (uint16_t code : codes)
                out.append({EV_KEY, code, 1});
            appendSyn(out);
            for (int i = codes.size() - 1; i >= 0; --i)
                out.append({EV_KEY, codes[i], 0});
            appendSyn(out);
        }
        return out;
    }

    // 目盛り単位の軸をキーに置き換えているときは、高分解能ホイールの変化量を捨てる。
    if (m_spec && relCode == REL_WHEEL_HI_RES) {
        const uint32_t hiSynthetic = value > 0 ? kCodeScrollUp : kCodeScrollDown;
        const auto *hiCtrl = findControlByEvdevCode(*m_spec, m_sidePlate, hiSynthetic, m_profile.stickMode);
        if (hiCtrl && wheelReplaced(*hiCtrl))
            return out;
    }

    out.append({EV_REL, relCode, value});
    appendSyn(out);
    return out;
}

QList<OutputEvent> RemapEngine::releaseAll() {
    QList<OutputEvent> out = resetStickState();
    QList<OutputEvent> keyReleases;
    for (auto it = m_held.constBegin(); it != m_held.constEnd(); ++it) {
        if (it.value().swallowed)
            continue;
        for (int i = it.value().codes.size() - 1; i >= 0; --i)
            keyReleases.append({EV_KEY, it.value().codes[i], 0});
    }
    m_held.clear();
    m_hypershiftHeld.clear();
    if (!keyReleases.isEmpty()) {
        appendSyn(keyReleases);
        out.append(keyReleases);
    }
    return out;
}

} // namespace omapse
