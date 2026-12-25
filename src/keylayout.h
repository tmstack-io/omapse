#pragma once

#include "devices.h"

#include <QHash>
#include <QString>
#include <QStringList>

namespace omapse {

/// キーボードの配列の名前。Hyprlandがキーボードごとに持つ項目と同じ。
struct KeyboardLayout {
    QString rules;
    QString model;
    QString layout = "us";
    QString variant;
    QString options;
    int index = 0; // layoutにカンマ区切りで複数あるときの、今使っている番号

    bool operator==(const KeyboardLayout &other) const {
        return rules == other.rules && model == other.model && layout == other.layout && variant == other.variant
               && options == other.options && index == other.index;
    }
};

/// 配列に合わせたキーの名前。文字を出すキーは、その配列で実際に出る文字を名前にする。
/// 割り当てに保存するのはキーの名前（"KEY_EQUAL"など）で、配列が変わっても変わらない。
class KeyLabels {
public:
    /// どのキーも、US配列での名前のままにする。
    KeyLabels() = default;
    /// 配列を組み立てられなければ、警告を記録して、US配列での名前のままにする。
    explicit KeyLabels(const KeyboardLayout &layout);

    /// 一覧と図に出すキーの名前。同じ文字を出すキーが複数あれば、US配列での名前を添える。
    QString label(const KeyToken &token) const;
    /// Shiftを押しながら出る文字。ほかのキーやShiftなしで出せる文字と、Shiftで変わらないキーでは空。
    QString shiftedLabel(const KeyToken &token) const;
    /// その文字を出すキー。Shiftが要るときは*shiftedをtrueにする。shiftHeldなら、Shiftで出すキーを先に探す。
    /// 見つからなければnullptr。
    const KeyToken *tokenForCharacter(char32_t character, bool shiftHeld, bool *shifted) const;
    /// 修飾キーとキーの組み合わせの表示。例: "Ctrl+Shift+T"
    QString formatKeyCombo(const QStringList &modifiers, const QString &keyToken) const;

private:
    QHash<QString, QString> m_plain;   // キーの名前 → 表示
    QHash<QString, QString> m_shifted; // キーの名前 → Shiftで出る文字
    QHash<char32_t, const KeyToken *> m_byPlain;
    QHash<char32_t, const KeyToken *> m_byShifted;
};

} // namespace omapse
