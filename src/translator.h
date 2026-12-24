#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonValue>
#include <QLocale>
#include <QReadWriteLock>
#include <QTimer>
#include <QTranslator>

// OmarchyのSetup > Region > Languageで選んだ言語に追随する。カタログは英語の原文から
// 訳文への平らなJSONオブジェクトで、Omarchyの言語コードごとに1つ持つ
// （i18n/da.json、i18n/pt-BR.json）。そのためQMLは素のqsTr("Save")、C++は
// tr("Save")のままでよい。個数付きの文字列qsTr("%n clips", "", count)は、
// CLDRの分類をキーにした複数形のオブジェクトに対応する
// （{"one": "%n klip", "other": "%n klip"}）。
class Translator : public QTranslator {
    Q_OBJECT
    Q_PROPERTY(QString language READ language NOTIFY changed)

public:
    explicit Translator(const QString &languageFile = {}, const QString &catalogDirectory = ":/i18n",
                        QObject *parent = nullptr);
    ~Translator() override;

    QString language() const;
    bool isEmpty() const override;
    QString translate(const char *context, const char *sourceText, const char *disambiguation = nullptr,
                      int n = -1) const override;

    static QString readLanguage(const QString &path);
    static QString pluralCategory(const QString &language, long long count);
    static QLocale formatLocale(const QString &language);

signals:
    void changed();

private:
    void reload();

    QString m_languageFile;
    QString m_catalogDirectory;
    // 訳文と、それを持っていたカタログの言語。個数付きの文字列が英語へ戻ったときに、
    // 英語の複数形の規則を使うため。
    struct Entry {
        QJsonValue value;
        QString language;
    };

    // translate()はワーカースレッドからも呼ばれる（アプリのバックグラウンドのエラーなど）。
    // 一方で、言語の切り替えはGUIスレッドでカタログを置き換える。
    mutable QReadWriteLock m_lock;
    QString m_language;
    QHash<QString, Entry> m_strings;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};
