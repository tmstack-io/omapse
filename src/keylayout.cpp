#include "keylayout.h"

#include <QChar>
#include <QDebug>
#include <xkbcommon/xkbcommon.h>

namespace omapse {

KeyLabels::KeyLabels(const KeyboardLayout &layout) {
    const QByteArray rules = layout.rules.toUtf8();
    const QByteArray model = layout.model.toUtf8();
    const QByteArray name = layout.layout.toUtf8();
    const QByteArray variant = layout.variant.toUtf8();
    const QByteArray options = layout.options.toUtf8();
    const xkb_rule_names names{rules.constData(), model.constData(), name.constData(), variant.constData(),
                               options.constData()};
    xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    xkb_keymap *keymap = context ? xkb_keymap_new_from_names(context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS) : nullptr;
    if (!keymap) {
        qWarning().noquote() << "Could not build the keyboard layout" << layout.layout << layout.variant
                             << layout.options << "- the keys are named as on a US layout.";
        xkb_context_unref(context);
        return;
    }

    // キーがその段で出すキーシンボル。1つに決まらなければ0。xkbのキーコードは、evdevのコードに8を足した値。
    auto symbol = [&](const KeyToken &token, xkb_level_index_t level) -> xkb_keysym_t {
        const xkb_keysym_t *symbols = nullptr;
        const int count = xkb_keymap_key_get_syms_by_level(keymap, token.evdevCode + 8, xkb_layout_index_t(layout.index),
                                                           level, &symbols);
        return count == 1 ? symbols[0] : XKB_KEY_NoSymbol;
    };
    // 画面に出せる文字。空白や制御文字、文字を出さないキーでは0。
    auto character = [&](const KeyToken &token, xkb_level_index_t level) -> char32_t {
        const char32_t c = xkb_keysym_to_utf32(symbol(token, level));
        return QChar::isPrint(c) && !QChar::isSpace(c) ? c : 0;
    };

    QHash<QString, int> uses;
    for (const KeyToken &token : knownKeyTokens()) {
        if (!token.character)
            continue;
        if (const char32_t c = QChar::toUpper(character(token, 0))) {
            const QString text = QString::fromUcs4(&c, 1);
            m_plain.insert(token.token, text);
            ++uses[text];
            if (!m_byPlain.contains(c))
                m_byPlain.insert(c, &token);
            continue;
        }
        // 文字を出さないキーは、キーシンボルの名前を出す。例: 日本語配列の"Zenkaku Hankaku"
        char symbolName[64];
        if (xkb_keysym_get_name(symbol(token, 0), symbolName, sizeof(symbolName)) > 0)
            m_plain.insert(token.token, QString::fromLatin1(symbolName).replace('_', ' '));
    }
    for (const KeyToken &token : knownKeyTokens()) {
        if (!token.character)
            continue;
        if (uses.value(m_plain.value(token.token)) > 1)
            m_plain[token.token] = QString("%1 (%2)").arg(m_plain.value(token.token), token.label);
        const char32_t c = character(token, 1);
        if (c == 0 || m_byPlain.contains(QChar::toUpper(c)) || m_byShifted.contains(c))
            continue;
        m_shifted.insert(token.token, QString::fromUcs4(&c, 1));
        m_byShifted.insert(c, &token);
    }

    xkb_keymap_unref(keymap);
    xkb_context_unref(context);
}

QString KeyLabels::label(const KeyToken &token) const {
    return m_plain.value(token.token, token.label);
}

QString KeyLabels::shiftedLabel(const KeyToken &token) const {
    return m_shifted.value(token.token);
}

const KeyToken *KeyLabels::tokenForCharacter(char32_t character, bool shiftHeld, bool *shifted) const {
    const KeyToken *plain = m_byPlain.value(QChar::toUpper(character));
    const KeyToken *withShift = m_byShifted.value(character);
    const bool useShift = withShift && (shiftHeld || !plain);
    *shifted = useShift;
    return useShift ? withShift : plain;
}

QString KeyLabels::formatKeyCombo(const QStringList &modifiers, const QString &keyToken) const {
    QStringList parts;
    static const QStringList kModifiers{"Ctrl", "Shift", "Alt", "Super"};
    for (const QString &mod : kModifiers) {
        if (modifiers.contains(mod))
            parts << mod;
    }
    if (!keyToken.isEmpty()) {
        if (const auto *tok = findKeyByToken(keyToken))
            parts << label(*tok);
        else
            parts << keyToken;
    }
    return parts.join("+");
}

} // namespace omapse
