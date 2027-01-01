#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include <linux/input-event-codes.h>

#include "backend.h"
#include "config.h"
#include "daemonlink.h"
#include "devicemode.h"
#include "devices.h"
#include "dockprobe.h"
#include "onboard.h"
#include "razerreport.h"
#include "evdevrunner.h"
#include "hyprlandwatcher.h"
#include "remapengine.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

/// 部品の中央を左ボタンで押す。表示されたばかりの部品は次の描画で配置されるので、1回描かせてから押す。
void click(QQuickWindow *window, QQuickItem *target) {
    QSignalSpy frame(window, &QQuickWindow::frameSwapped);
    window->update();
    QVERIFY(frame.wait());
    const QPointF center = target->mapToScene(QPointF(target->width() / 2, target->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center.toPoint());
}

/// 開いているポップアップの中から、名前で部品を探す。
QQuickItem *popupItem(QObject *popup, const QString &name) {
    return item(popup->property("contentItem").value<QQuickItem *>(), name);
}

/// 文字列を1文字ずつ打つ。
void type(QQuickWindow *window, const QByteArray &text) {
    for (const char c : text)
        QTest::keyClick(window, c);
}

QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    // 開いているウィンドウの問い合わせにはclients.jsonを、機器の問い合わせにはdevices.jsonを、ほかにはresponse.jsonを返す。
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\nif [[ \" $* \" == *' clients '* ]]; then cat '"
                       + directory.toUtf8() + "/clients.json'; elif [[ \" $* \" == *' devices '* ]]; then cat '"
                       + directory.toUtf8() + "/devices.json' 2>/dev/null; else cat '" + directory.toUtf8()
                       + "/response.json'; fi\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class OmapseTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void deviceCatalogMatchesTheSupportedModels() {
        using namespace omapse;
        QCOMPARE(supportedDevices().size(), 4);

        const auto *tartarus = matchHardwareDevice(0x1532, 0x02eb, "Razer Tartarus V2 Pro");
        QVERIFY(tartarus != nullptr);
        QCOMPARE(tartarus->id, QString("tartarus-v2-pro"));

        const auto *viper = matchHardwareDevice(0x1532, 0x00c1, "Razer Viper V3 Pro");
        QVERIFY(viper != nullptr);
        QCOMPARE(viper->id, QString("viper-v3-pro"));

        const auto *naga = matchHardwareDevice(0x1532, 0x00e8, "Razer Naga V3 Pro");
        QVERIFY(naga != nullptr);
        QCOMPARE(naga->id, QString("naga-v3-pro"));
        QCOMPARE(naga->sidePlates, (QStringList{"2", "6", "12"}));

        const int nagaTop = controlsForVariant(*naga, "2").size() - 2;
        QCOMPARE(controlsForVariant(*naga, "6").size(), nagaTop + 6);
        QCOMPARE(controlsForVariant(*naga, "12").size(), nagaTop + 12);

        // 6ボタンのプレートは番号が一周するので、4番は3番の下、6番は1番の下にある。
        QCOMPARE(findControl(*naga, "p6_4")->x, findControl(*naga, "p6_3")->x);
        QCOMPARE(findControl(*naga, "p6_6")->x, findControl(*naga, "p6_1")->x);
        QVERIFY(findControl(*naga, "p6_4")->y > findControl(*naga, "p6_3")->y);

        // 設定命令を送る先と通知が届く先は、実機で確かめたインターフェース。
        QCOMPARE(tartarus->configInterface, 3);
        QCOMPARE(tartarus->reportInterface, 1);
        QCOMPARE(naga->rawMouseInterface, 0);
        // 通知でしか届かないボタンは、機器が送る番号を合成の入力コードに持つ。
        QCOMPARE(findControl(*tartarus, "stick_click")->evdevCode, kCodeVendorButton + 0x69);
        QCOMPARE(findControl(*viper, "dpi")->evdevCode, kCodeVendorButton + 0x52);
        // DPIを切り替えられるのはマウスだけ。既定の動作は通常モードと同じ。
        QCOMPARE(tartarus->dpiMax, 0);
        QVERIFY(viper->dpiMax > 0 && naga->dpiMax > 0);
        QCOMPARE(findControl(*viper, "dpi")->defaultOutput, kCodeDpiNext);
        QCOMPARE(findControl(*naga, "edge_1")->defaultOutput, kCodeDpiUp);
        QCOMPARE(findControl(*naga, "edge_2")->defaultOutput, kCodeDpiDown);
        QCOMPARE(findControl(*naga, "top_2")->evdevCode, kCodeVendorButton + 0xd2);
        // Tartarusの27キーは、印字の番号の順に初期値のキーが届く。
        QCOMPARE(findControl(*tartarus, "k01")->evdevCode, uint32_t(KEY_GRAVE));
        QCOMPARE(findControl(*tartarus, "k27")->evdevCode, uint32_t(KEY_SPACE));

        // レシーバーの番号は、その機器の製品番号の一部。
        QVERIFY(tartarus->receiverProductIds.isEmpty());
        QCOMPARE(viper->receiverProductIds, (QList<uint16_t>{0x00c1, 0x00b8}));
        for (const auto &spec : supportedDevices())
            for (const uint16_t pid : spec.receiverProductIds)
                QVERIFY(spec.productIds.contains(pid));
    }

    void keyboardLayoutMatchesTheHardware() {
        using namespace omapse;
        const auto *keyboard = matchHardwareDevice(0x1532, 0x02a5, "Razer BlackWidow V4 75%");
        QVERIFY(keyboard != nullptr);
        QCOMPARE(keyboard->id, QString("blackwidow-v4-75"));
        QCOMPARE(keyboard->configInterface, 3);
        QCOMPARE(keyboard->reportInterface, 1);

        // Fnを含めて86キー（Fn以外の85個が通常のキー）と、丸ボタン2個、ローラーの上下。
        int keys = 0;
        QSet<QString> ids;
        QSet<uint32_t> codes;
        for (const ControlSpec &ctrl : keyboard->controls) {
            if (ctrl.evdevCode <= 0xFFFF)
                ++keys;
            ids.insert(ctrl.id);
            codes.insert(ctrl.evdevCode);
            QVERIFY2(ctrl.x >= 0 && ctrl.x + ctrl.w <= 1 && ctrl.y >= 0 && ctrl.y + ctrl.h <= 1, qPrintable(ctrl.id));
        }
        QCOMPARE(keys, 85);
        QCOMPARE(keyboard->controls.size(), 90);
        QCOMPARE(ids.size(), 90);
        QCOMPARE(codes.size(), 90);
        // 図の中でキーが重ならない。
        for (const ControlSpec &a : keyboard->controls) {
            for (const ControlSpec &b : keyboard->controls) {
                const bool apart = a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y;
                QVERIFY2(a.id == b.id || apart, qPrintable(a.id + " overlaps " + b.id));
            }
        }

        // Fnは通知で届き、既定でHypershiftのボタンになる。
        QCOMPARE(findControl(*keyboard, "fn")->evdevCode, kCodeVendorButton + 0x01);
        QCOMPARE(findControl(*keyboard, "fn")->defaultOutput, kCodeHypershift);
        QCOMPARE(findControl(*keyboard, "media_left")->evdevCode, kCodeVendorButton + 0x55);
        QCOMPARE(findControl(*keyboard, "media_right")->evdevCode, kCodeVendorButton + 0x52);
        // スイッチの並びは、右Shiftの右に上矢印、Fnの右に右Ctrlと左・下・右の矢印。
        QVERIFY(findControl(*keyboard, "key_rightshift")->x < findControl(*keyboard, "key_up")->x);
        QVERIFY(findControl(*keyboard, "fn")->x < findControl(*keyboard, "key_rightctrl")->x);
        QVERIFY(findControl(*keyboard, "key_rightctrl")->x < findControl(*keyboard, "key_left")->x);
        // 既定の動作に使うキーは、割り当て先としても選べる。
        for (const ControlSpec &ctrl : keyboard->controls) {
            for (const uint32_t code : {ctrl.defaultOutput, ctrl.hypershiftOutput})
                QVERIFY2(code == 0 || findKeyByEvdevCode(code), qPrintable(ctrl.id));
            if (ctrl.evdevCode <= 0xFFFF)
                QVERIFY2(findKeyByEvdevCode(ctrl.evdevCode), qPrintable(ctrl.id));
        }
    }

    void keyboardKeepsItsNormalModeActions() {
        using namespace omapse;
        const auto *keyboard = findDeviceSpec("blackwidow-v4-75");
        RemapEngine engine(keyboard);
        engine.setProfile({});
        QString ctrlId;
        const uint32_t fn = findControl(*keyboard, "fn")->evdevCode;

        // キーはそのまま通す。
        QCOMPARE(engine.processKey(KEY_Q, 1, &ctrlId)[0], (OutputEvent{EV_KEY, KEY_Q, 1}));
        QCOMPARE(ctrlId, QString("key_q"));
        QCOMPARE(engine.processKey(KEY_Q, 0)[0], (OutputEvent{EV_KEY, KEY_Q, 0}));

        // ローラーと丸ボタンは、割り当てがなければ通常モードと同じキーを出す。
        const auto up = engine.processRel(REL_WHEEL, 1, &ctrlId);
        QCOMPARE(ctrlId, QString("roller_up"));
        QCOMPARE(up.size(), 4);
        QCOMPARE(up[0], (OutputEvent{EV_KEY, KEY_VOLUMEUP, 1}));
        QCOMPARE(up[2], (OutputEvent{EV_KEY, KEY_VOLUMEUP, 0}));
        QVERIFY(engine.processRel(REL_WHEEL_HI_RES, 120).isEmpty());
        QCOMPARE(engine.processRel(REL_WHEEL, -1)[0], (OutputEvent{EV_KEY, KEY_VOLUMEDOWN, 1}));
        QVERIFY(engine.processRel(REL_WHEEL_HI_RES, -120).isEmpty());
        QCOMPARE(engine.processKey(kCodeVendorButton + 0x55, 1)[0], (OutputEvent{EV_KEY, KEY_PLAYPAUSE, 1}));
        QCOMPARE(engine.processKey(kCodeVendorButton + 0x55, 0)[0], (OutputEvent{EV_KEY, KEY_PLAYPAUSE, 0}));
        QCOMPARE(engine.processKey(kCodeVendorButton + 0x52, 1)[0], (OutputEvent{EV_KEY, KEY_MUTE, 1}));
        QCOMPARE(engine.processKey(kCodeVendorButton + 0x52, 0)[0], (OutputEvent{EV_KEY, KEY_MUTE, 0}));

        // Fnは既定でHypershift。自分では何も出さず、押している間は、組み合わせのあるキーだけが変わる。
        QVERIFY(engine.processKey(fn, 1, &ctrlId).isEmpty());
        QCOMPARE(ctrlId, QString("fn"));
        QCOMPARE(engine.processKey(KEY_PAGEUP, 1)[0], (OutputEvent{EV_KEY, KEY_HOME, 1}));
        QCOMPARE(engine.processKey(KEY_PAGEUP, 2)[0], (OutputEvent{EV_KEY, KEY_HOME, 2}));
        QCOMPARE(engine.processKey(KEY_F1, 1)[0], (OutputEvent{EV_KEY, KEY_F1, 1}));
        QCOMPARE(engine.processKey(KEY_F1, 0)[0], (OutputEvent{EV_KEY, KEY_F1, 0}));
        // Fnを先に離しても、押したときのキーを離す。
        QVERIFY(engine.processKey(fn, 0).isEmpty());
        QCOMPARE(engine.processKey(KEY_PAGEUP, 0)[0], (OutputEvent{EV_KEY, KEY_HOME, 0}));
        QCOMPARE(engine.processKey(KEY_PAGEUP, 1)[0], (OutputEvent{EV_KEY, KEY_PAGEUP, 1}));
        QCOMPARE(engine.processKey(KEY_PAGEUP, 0)[0], (OutputEvent{EV_KEY, KEY_PAGEUP, 0}));

        const QList<QPair<uint32_t, uint16_t>> combos = {
            {KEY_P, KEY_SYSRQ}, {KEY_DELETE, KEY_SLEEP}, {KEY_PAGEDOWN, KEY_END}, {KEY_INSERT, KEY_NUMLOCK}};
        engine.processKey(fn, 1);
        for (const auto &combo : combos) {
            QCOMPARE(engine.processKey(combo.first, 1)[0], (OutputEvent{EV_KEY, combo.second, 1}));
            QCOMPARE(engine.processKey(combo.first, 0)[0], (OutputEvent{EV_KEY, combo.second, 0}));
        }
        engine.processKey(fn, 0);

        // 組み合わせは、そのキーの標準レイヤーの割り当てより優先する。割り当ては、Fnを押していないときに効く。
        Profile swapped;
        swapped.bindings.insert("key_pageup", {ActionKind::KeyCombo, {}, "KEY_F13"});
        swapped.bindings.insert("key_up", {ActionKind::KeyCombo, {}, "KEY_RIGHTSHIFT"});
        swapped.bindings.insert("roller_up", {ActionKind::Disabled, {}, {}});
        engine.setProfile(swapped);
        QCOMPARE(engine.processKey(KEY_PAGEUP, 1)[0], (OutputEvent{EV_KEY, KEY_F13, 1}));
        QCOMPARE(engine.processKey(KEY_PAGEUP, 0)[0], (OutputEvent{EV_KEY, KEY_F13, 0}));
        QCOMPARE(engine.processKey(KEY_UP, 1)[0], (OutputEvent{EV_KEY, KEY_RIGHTSHIFT, 1}));
        QCOMPARE(engine.processKey(KEY_UP, 0)[0], (OutputEvent{EV_KEY, KEY_RIGHTSHIFT, 0}));
        engine.processKey(fn, 1);
        QCOMPARE(engine.processKey(KEY_PAGEUP, 1)[0], (OutputEvent{EV_KEY, KEY_HOME, 1}));
        QCOMPARE(engine.processKey(KEY_PAGEUP, 0)[0], (OutputEvent{EV_KEY, KEY_HOME, 0}));
        engine.processKey(fn, 0);
        // Hypershiftレイヤーの割り当ては、組み合わせより優先する。無効にすれば、組み合わせのキーも出ない。
        swapped.hypershiftBindings.insert("key_p", {ActionKind::KeyCombo, {}, "KEY_F18"});
        swapped.hypershiftBindings.insert("key_delete", {ActionKind::Disabled, {}, {}});
        engine.setProfile(swapped);
        engine.processKey(fn, 1);
        QCOMPARE(engine.processKey(KEY_P, 1)[0], (OutputEvent{EV_KEY, KEY_F18, 1}));
        QCOMPARE(engine.processKey(KEY_P, 0)[0], (OutputEvent{EV_KEY, KEY_F18, 0}));
        QVERIFY(engine.processKey(KEY_DELETE, 1).isEmpty());
        QVERIFY(engine.processKey(KEY_DELETE, 0).isEmpty());
        QCOMPARE(engine.processKey(KEY_PAGEDOWN, 1)[0], (OutputEvent{EV_KEY, KEY_END, 1}));
        QCOMPARE(engine.processKey(KEY_PAGEDOWN, 0)[0], (OutputEvent{EV_KEY, KEY_END, 0}));
        engine.processKey(fn, 0);
        QCOMPARE(engine.processKey(KEY_P, 1)[0], (OutputEvent{EV_KEY, KEY_P, 1}));
        QCOMPARE(engine.processKey(KEY_P, 0)[0], (OutputEvent{EV_KEY, KEY_P, 0}));
        // 無効にしたローラーは、キーもスクロールも出さない。
        QVERIFY(engine.processRel(REL_WHEEL, 1).isEmpty());
        QVERIFY(engine.processRel(REL_WHEEL_HI_RES, 120).isEmpty());

        // Fnに別のキーを割り当てると、Fnはそのキーになり、組み合わせは働かない。無効にしたときも働かない。
        Profile fnBound;
        fnBound.bindings.insert("fn", {ActionKind::KeyCombo, {}, "KEY_F14"});
        engine.setProfile(fnBound);
        QCOMPARE(engine.processKey(fn, 1)[0], (OutputEvent{EV_KEY, KEY_F14, 1}));
        QCOMPARE(engine.processKey(KEY_PAGEUP, 1)[0], (OutputEvent{EV_KEY, KEY_PAGEUP, 1}));
        QCOMPARE(engine.processKey(KEY_PAGEUP, 0)[0], (OutputEvent{EV_KEY, KEY_PAGEUP, 0}));
        QCOMPARE(engine.processKey(fn, 0)[0], (OutputEvent{EV_KEY, KEY_F14, 0}));
        Profile fnDisabled;
        fnDisabled.bindings.insert("fn", {ActionKind::Disabled, {}, {}});
        engine.setProfile(fnDisabled);
        QVERIFY(engine.processKey(fn, 1).isEmpty());
        QCOMPARE(engine.processKey(KEY_PAGEUP, 1)[0], (OutputEvent{EV_KEY, KEY_PAGEUP, 1}));
        QCOMPARE(engine.processKey(KEY_PAGEUP, 0)[0], (OutputEvent{EV_KEY, KEY_PAGEUP, 0}));
        QVERIFY(engine.processKey(fn, 0).isEmpty());

        // マウスのホイールは、割り当てがなければスクロールのまま通す。
        RemapEngine mouse(findDeviceSpec("viper-v3-pro"));
        mouse.setProfile({});
        QCOMPARE(mouse.processRel(REL_WHEEL, 1)[0], (OutputEvent{EV_REL, REL_WHEEL, 1}));
        QCOMPARE(mouse.processRel(REL_WHEEL_HI_RES, 120)[0], (OutputEvent{EV_REL, REL_WHEEL_HI_RES, 120}));
    }

    void udevRuleCoversEverySupportedProduct() {
        using namespace omapse;
        QFile file(QFINDTESTDATA("../share/70-omapse.rules"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString rules = QString::fromUtf8(file.readAll());
        const auto match = QRegularExpression("SUBSYSTEM==\"input\".*ATTRS\\{idProduct\\}==\"([0-9a-f|]+)\"").match(rules);
        QVERIFY(match.hasMatch());
        const QStringList allowed = match.captured(1).split('|');

        QStringList wanted{QString::number(kMouseDockProProductId, 16).rightJustified(4, '0')};
        for (const auto &spec : supportedDevices())
            for (const uint16_t pid : spec.productIds)
                wanted << QString::number(pid, 16).rightJustified(4, '0');
        for (const QString &pid : wanted)
            QVERIFY2(allowed.contains(pid), qPrintable(pid));
        QCOMPARE(allowed.size(), wanted.size());

        // hidrawの行も同じ製品を許可する。
        const auto hidraw = QRegularExpression("SUBSYSTEM==\"hidraw\".*ATTRS\\{idProduct\\}==\"([0-9a-f|]+)\"").match(rules);
        QVERIFY(hidraw.hasMatch());
        QCOMPARE(hidraw.captured(1), match.captured(1));
    }

    void configSavesAtomicallyAndReloads() {
        using namespace omapse;
        QTemporaryDir dir;
        const QString path = dir.filePath("omapse/config.json");

        AppConfig cfg = AppConfig::makeDefault();
        auto &tartarus = cfg.devices["tartarus-v2-pro"];
        Profile gaming;
        gaming.id = "gaming";
        gaming.name = "Gaming";
        gaming.appRules = {"steam_app_*", "cs2"};
        gaming.stickMode = "analog";
        gaming.analogStick = "right";
        gaming.stickRotated = true;
        gaming.bindings.insert("k01", {ActionKind::KeyCombo, {"Ctrl", "Shift"}, "KEY_T"});
        gaming.bindings.insert("k02", {ActionKind::Disabled, {}, {}});
        tartarus.profiles.append(gaming);
        tartarus.activeProfileId = "gaming";
        cfg.devices["naga-v3-pro"].sidePlate = "6";
        Profile *viperDefault = cfg.devices["viper-v3-pro"].findProfile("default");
        viperDefault->dpiStages = {800, 1200, 1600};
        viperDefault->dpiStage = 1;

        QString err;
        QVERIFY2(cfg.save(path, &err), qPrintable(err));
        const AppConfig loaded = AppConfig::load(path, &err);
        QVERIFY2(err.isEmpty(), qPrintable(err));

        QCOMPARE(loaded.devices["naga-v3-pro"].sidePlate, QString("6"));
        QCOMPARE(loaded.devices["viper-v3-pro"].defaultProfile()->dpiStages, (QList<int>{800, 1200, 1600}));
        QCOMPARE(loaded.devices["viper-v3-pro"].defaultProfile()->dpiStage, 1);
        // ステージを持たないプロファイルは、機器から取り込むまで空のまま。
        QVERIFY(loaded.devices["naga-v3-pro"].defaultProfile()->dpiStages.isEmpty());
        // 手で書いた設定は、低い順に並べ、範囲外と重複を落とし、有効なステージを範囲に収める。
        const Profile edited = Profile::fromJson(QJsonObject{
            {"id", "x"}, {"dpiStages", QJsonArray{1600, 50, 800, 800, 400}}, {"dpiStage", 9}});
        QCOMPARE(edited.dpiStages, (QList<int>{400, 800, 1600}));
        QCOMPARE(edited.dpiStage, 2);
        const Profile *reloaded = loaded.devices["tartarus-v2-pro"].findProfile("gaming");
        QVERIFY(reloaded != nullptr);
        QCOMPARE(reloaded->appRules, (QStringList{"steam_app_*", "cs2"}));
        QCOMPARE(reloaded->stickMode, QString("analog"));
        QCOMPARE(reloaded->analogStick, QString("right"));
        QVERIFY(reloaded->stickRotated);
        QVERIFY(!loaded.devices["tartarus-v2-pro"].defaultProfile()->stickRotated);
        QCOMPARE(reloaded->bindings["k01"].displayText(KeyLabels()), QString("Ctrl+Shift+T"));
        QCOMPARE(reloaded->bindings["k02"].kind, ActionKind::Disabled);
        QVERIFY(reloaded->matchesWindow("steam_app_730"));
        QVERIFY(reloaded->matchesWindow("CS2"));
        QVERIFY(!reloaded->matchesWindow("firefox"));
    }

    void remapEngineTranslatesAndPreventsStuckKeys() {
        using namespace omapse;
        const auto *tartarus = findDeviceSpec("tartarus-v2-pro");
        QVERIFY(tartarus != nullptr);

        Profile p1;
        p1.id = "p1";
        p1.bindings.insert("k02", {ActionKind::KeyCombo, {"Ctrl"}, "KEY_C"});
        p1.bindings.insert("k03", {ActionKind::Disabled, {}, {}});
        p1.bindings.insert("thumb_2", {ActionKind::KeyCombo, {}, "KEY_F13"});

        Profile p2;
        p2.id = "p2";
        p2.bindings.insert("k02", {ActionKind::KeyCombo, {"Super"}, "KEY_2"});

        RemapEngine engine(tartarus);
        engine.setProfile(p1);

        // k02（KEY_1）を押すと、Ctrl押下 + C押下 + SYNを出す。
        QString ctrlId;
        const auto down = engine.processKey(KEY_1, 1, &ctrlId);
        QCOMPARE(ctrlId, QString("k02"));
        QCOMPARE(down.size(), 3);
        QCOMPARE(down[0], (OutputEvent{EV_KEY, KEY_LEFTCTRL, 1}));
        QCOMPARE(down[1], (OutputEvent{EV_KEY, KEY_C, 1}));

        // KEY_1を物理的に押したまま、プロファイルを切り替える。
        engine.setProfile(p2);

        // KEY_1を離したら、Super+2ではなく、押したときのC + Ctrlを離す。
        const auto up = engine.processKey(KEY_1, 0);
        QCOMPARE(up.size(), 3);
        QCOMPARE(up[0], (OutputEvent{EV_KEY, KEY_C, 0}));
        QCOMPARE(up[1], (OutputEvent{EV_KEY, KEY_LEFTCTRL, 0}));

        // 無効にしたキー（k03 = KEY_2）は、押しても離しても何も出さない。
        engine.setProfile(p1);
        QVERIFY(engine.processKey(KEY_2, 1).isEmpty());
        QVERIFY(engine.processKey(KEY_2, 0).isEmpty());

        // 割り当てのないキーは、そのまま通す。
        const auto plain = engine.processKey(KEY_Q, 1, &ctrlId);
        QCOMPARE(ctrlId, QString("k08"));
        QCOMPARE(plain[0], (OutputEvent{EV_KEY, KEY_Q, 1}));
        engine.processKey(KEY_Q, 0);

        // 通知で届くボタンは、割り当てたキーを出す。割り当てがなければ何も出さない。
        const auto thumb = engine.processKey(kCodeVendorButton + 0x67, 1, &ctrlId);
        QCOMPARE(ctrlId, QString("thumb_2"));
        QCOMPARE(thumb[0], (OutputEvent{EV_KEY, KEY_F13, 1}));
        QCOMPARE(engine.processKey(kCodeVendorButton + 0x67, 0)[0], (OutputEvent{EV_KEY, KEY_F13, 0}));
        QVERIFY(engine.processKey(kCodeVendorButton + 0x68, 1, &ctrlId).isEmpty());
        QCOMPARE(ctrlId, QString("thumb_3"));
        QVERIFY(engine.processKey(kCodeVendorButton + 0x68, 0).isEmpty());
        // 機器の定義にない番号は捨てる。
        QVERIFY(engine.processKey(kCodeVendorButton + 0x7f, 1, &ctrlId).isEmpty());
        QVERIFY(ctrlId.isEmpty());

        // 音量アップに割り当てたホイール上は、1回の押下と解放を出し、高分解能スクロールを捨てる。
        const auto *viper = findDeviceSpec("viper-v3-pro");
        Profile wheelProfile;
        wheelProfile.bindings.insert("scroll_up", {ActionKind::KeyCombo, {}, "KEY_VOLUMEUP"});
        RemapEngine mouse(viper);
        mouse.setProfile(wheelProfile);
        const auto wheel = mouse.processRel(REL_WHEEL, 1, &ctrlId);
        QCOMPARE(ctrlId, QString("scroll_up"));
        QCOMPARE(wheel.size(), 4);
        QCOMPARE(wheel[0], (OutputEvent{EV_KEY, KEY_VOLUMEUP, 1}));
        QCOMPARE(wheel[2], (OutputEvent{EV_KEY, KEY_VOLUMEUP, 0}));
        QVERIFY(mouse.processRel(REL_WHEEL_HI_RES, 120).isEmpty());

        // Nagaのチルトは合成の入力として届く。
        const auto *naga = findDeviceSpec("naga-v3-pro");
        Profile tiltProfile;
        tiltProfile.bindings.insert("tilt_left", {ActionKind::KeyCombo, {}, "KEY_F14"});
        RemapEngine nagaEngine(naga);
        nagaEngine.setProfile(tiltProfile, "12");
        QCOMPARE(nagaEngine.processKey(kCodeTiltLeft, 1, &ctrlId)[0], (OutputEvent{EV_KEY, KEY_F14, 1}));
        QCOMPARE(ctrlId, QString("tilt_left"));
        QCOMPARE(nagaEngine.releaseAll()[0], (OutputEvent{EV_KEY, KEY_F14, 0}));

        // 割り当てのないキーも、押したままなら離す。離した後の解放は、もう一度そのまま通す。
        QCOMPARE(nagaEngine.processKey(KEY_P, 1)[0], (OutputEvent{EV_KEY, KEY_P, 1}));
        QCOMPARE(nagaEngine.releaseAll()[0], (OutputEvent{EV_KEY, KEY_P, 0}));
        QVERIFY(nagaEngine.releaseAll().isEmpty());
        QCOMPARE(nagaEngine.processKey(KEY_P, 0)[0], (OutputEvent{EV_KEY, KEY_P, 0}));

        // 同じキーを送るサイドボタンは、付いているプレートの割り当てで変換する。
        Profile plates;
        plates.bindings.insert("p12_1", {ActionKind::KeyCombo, {}, "KEY_F15"});
        plates.bindings.insert("p6_1", {ActionKind::KeyCombo, {}, "KEY_F16"});
        plates.bindings.insert("p12_2", {ActionKind::KeyCombo, {"Ctrl", "Shift"}, ""});
        plates.bindings.insert("p12_3", {ActionKind::KeyCombo, {"RAlt", "Ctrl"}, "KEY_N"});
        nagaEngine.setProfile(plates, "12");
        // 修飾キーだけの割り当ては、その修飾キーを押して離す。
        const auto modifiersDown = nagaEngine.processKey(KEY_2, 1);
        QCOMPARE(modifiersDown[0], (OutputEvent{EV_KEY, KEY_LEFTCTRL, 1}));
        QCOMPARE(modifiersDown[1], (OutputEvent{EV_KEY, KEY_LEFTSHIFT, 1}));
        QCOMPARE(nagaEngine.processKey(KEY_2, 0)[0], (OutputEvent{EV_KEY, KEY_LEFTSHIFT, 0}));
        // 右側の修飾キーは、右側のキーを押す。
        const auto rightAlt = nagaEngine.processKey(KEY_3, 1);
        QCOMPARE(rightAlt[0], (OutputEvent{EV_KEY, KEY_LEFTCTRL, 1}));
        QCOMPARE(rightAlt[1], (OutputEvent{EV_KEY, KEY_RIGHTALT, 1}));
        QCOMPARE(rightAlt[2], (OutputEvent{EV_KEY, KEY_N, 1}));
        nagaEngine.processKey(KEY_3, 0);
        QCOMPARE(nagaEngine.processKey(KEY_1, 1, &ctrlId)[0], (OutputEvent{EV_KEY, KEY_F15, 1}));
        QCOMPARE(ctrlId, QString("p12_1"));
        // 押している途中でプレートが変わっても、押したときのキーを離す。
        nagaEngine.setProfile(plates, "6");
        QCOMPARE(nagaEngine.processKey(KEY_1, 0)[0], (OutputEvent{EV_KEY, KEY_F15, 0}));
        QCOMPARE(nagaEngine.processKey(KEY_1, 1, &ctrlId)[0], (OutputEvent{EV_KEY, KEY_F16, 1}));
        QCOMPARE(ctrlId, QString("p6_1"));
        nagaEngine.processKey(KEY_1, 0);
        // プレートが付いていなければ、どのプレートの割り当ても使わない。
        nagaEngine.setProfile(plates, "none");
        QCOMPARE(nagaEngine.processKey(KEY_1, 1, &ctrlId)[0], (OutputEvent{EV_KEY, KEY_1, 1}));
        QVERIFY(ctrlId.isEmpty());
    }

    void stickAxesBecomeDirectionKeys() {
        using namespace omapse;
        const auto *tartarus = findDeviceSpec("tartarus-v2-pro");
        QVERIFY(tartarus != nullptr);
        const int fixed = 27 + 4; // 27キーと、横の3ボタン、スティックの押し込み
        QCOMPARE(controlsForVariant(*tartarus, {}, "4way").size(), fixed + 4);
        QCOMPARE(controlsForVariant(*tartarus, {}, "8way").size(), fixed + 8);
        QCOMPARE(controlsForVariant(*tartarus, {}, "analog").size(), fixed + 1);

        RemapEngine engine(tartarus);
        QString sector;

        // 4方向: 割り当てがなければ矢印キーを出す。少し倒しただけでは出さない。
        Profile p4;
        p4.id = "four";
        engine.setProfile(p4);
        QVERIFY(engine.processStickAxis(ABS_Y, -8000, &sector).isEmpty());
        const auto up = engine.processStickAxis(ABS_Y, -30000, &sector);
        QCOMPARE(sector, QString("dpad_up"));
        QCOMPARE(up[0], (OutputEvent{EV_KEY, KEY_UP, 1}));
        // 出力先が左のときは、右スティックの軸を見ない。
        QVERIFY(engine.processStickAxis(ABS_RX, 30000).isEmpty());
        // 戻りきる手前までは押したままにし、中央で離す。
        QVERIFY(engine.processStickAxis(ABS_Y, -14000).isEmpty());
        const auto center = engine.processStickAxis(ABS_Y, 0, &sector);
        QVERIFY(sector.isEmpty());
        QCOMPARE(center[0], (OutputEvent{EV_KEY, KEY_UP, 0}));

        // 4方向でも、斜めに倒すと上下と左右の両方を出す。8方向のときに付けた斜めの割り当ては使わない。
        p4.bindings.insert("dpad_up_left", {ActionKind::KeyCombo, {}, "KEY_F15"});
        engine.setProfile(p4);
        engine.processStickAxis(ABS_Y, -30000);
        const auto diag4 = engine.processStickAxis(ABS_X, -30000, &sector);
        QCOMPARE(sector, QString("dpad_up_left"));
        QCOMPARE(diag4.size(), 2);
        QCOMPARE(diag4[0], (OutputEvent{EV_KEY, KEY_LEFT, 1}));
        // 縦を戻すと左だけになる: 上を離す。
        const auto left4 = engine.processStickAxis(ABS_Y, 0, &sector);
        QCOMPARE(sector, QString("dpad_left"));
        QCOMPARE(left4[0], (OutputEvent{EV_KEY, KEY_UP, 0}));
        engine.processStickAxis(ABS_X, 0);

        // 8方向: 割り当てのある斜めはそれだけを出し、上下左右へ戻るときも押し残しがない。
        Profile p8;
        p8.id = "eight";
        p8.stickMode = "8way";
        p8.analogStick = "right";
        p8.bindings.insert("dpad_up", {ActionKind::KeyCombo, {}, "KEY_W"});
        p8.bindings.insert("dpad_right", {ActionKind::KeyCombo, {}, "KEY_D"});
        p8.bindings.insert("dpad_up_right", {ActionKind::KeyCombo, {"Ctrl"}, "KEY_F15"});
        engine.setProfile(p8);

        // 出力先が右なので、右スティックの軸を見る。
        QVERIFY(engine.processStickAxis(ABS_Y, -30000).isEmpty());
        const auto upOnly = engine.processStickAxis(ABS_RY, -30000, &sector);
        QCOMPARE(sector, QString("dpad_up"));
        QCOMPARE(upOnly[0], (OutputEvent{EV_KEY, KEY_W, 1}));

        // 右へも倒すと斜めのdpad_up_rightになる: Wを離し、Ctrl+F15を押す。
        const auto diag = engine.processStickAxis(ABS_RX, 30000, &sector);
        QCOMPARE(sector, QString("dpad_up_right"));
        QCOMPARE(diag.size(), 4);
        QCOMPARE(diag[0], (OutputEvent{EV_KEY, KEY_W, 0}));
        QCOMPARE(diag[1], (OutputEvent{EV_KEY, KEY_LEFTCTRL, 1}));
        QCOMPARE(diag[2], (OutputEvent{EV_KEY, KEY_F15, 1}));

        // 横を戻すとdpad_upへ戻る: F15+Ctrlを離し、Wを押す。
        const auto backUp = engine.processStickAxis(ABS_RX, 0, &sector);
        QCOMPARE(sector, QString("dpad_up"));
        QCOMPARE(backUp[0], (OutputEvent{EV_KEY, KEY_F15, 0}));
        QCOMPARE(backUp[1], (OutputEvent{EV_KEY, KEY_LEFTCTRL, 0}));
        QCOMPARE(backUp[2], (OutputEvent{EV_KEY, KEY_W, 1}));
        engine.processStickAxis(ABS_RY, 0);

        // 割り当てのない斜め（下 + 左）は、隣り合う上下左右の両方を出す。
        engine.processStickAxis(ABS_RY, 30000);
        const auto unboundDiag = engine.processStickAxis(ABS_RX, -30000, &sector);
        QCOMPARE(sector, QString("dpad_down_left"));
        QCOMPARE(unboundDiag[0], (OutputEvent{EV_KEY, KEY_LEFT, 1}));

        // 倒している途中でアナログモードに変えると、押したままのキーを離す。以後は軸を見ない。
        Profile pAnalog;
        pAnalog.id = "analog";
        pAnalog.stickMode = "analog";
        pAnalog.analogStick = "right";
        const auto cleanup = engine.setProfile(pAnalog);
        QCOMPARE(cleanup.size(), 3);
        QCOMPARE(cleanup[0], (OutputEvent{EV_KEY, KEY_LEFT, 0}));
        QCOMPARE(cleanup[1], (OutputEvent{EV_KEY, KEY_DOWN, 0}));
        QVERIFY(engine.processStickAxis(ABS_RY, -30000, &sector).isEmpty());
        QVERIFY(sector.isEmpty());
    }

    /// 斜めの両端をまたぐとき、上下左右のうち必要なキーだけが変わる。
    void fourWayDiagonalWidth() {
        using namespace omapse;
        QCOMPARE(Profile::fromJson({}).diagonalWidth, 45);
        QCOMPARE(Profile::fromJson({{"diagonalWidth", 20}}).diagonalWidth, 45);
        // 長い軸を30000に固定し、短い軸を境界の少し手前と少し先に動かす。
        for (const auto [width, boundary] : {std::pair{15, 23020}, {30, 17321}, {45, 12426}}) {
            Profile profile;
            profile.diagonalWidth = width;
            const Profile saved = Profile::fromJson(profile.toJson());
            QCOMPARE(saved.diagonalWidth, width);
            RemapEngine engine(findDeviceSpec("tartarus-v2-pro"));
            engine.setProfile(saved);
            engine.processStickAxis(ABS_Y, -30000);
            QVERIFY(engine.processStickAxis(ABS_X, boundary - 5).isEmpty());
            QString sector;
            const auto diagonal = engine.processStickAxis(ABS_X, boundary + 5, &sector);
            QCOMPARE(sector, QString("dpad_up_right"));
            QCOMPARE(diagonal.first(), (OutputEvent{EV_KEY, KEY_RIGHT, 1}));
            QVERIFY(engine.processStickAxis(ABS_X, 30000).isEmpty());
            QVERIFY(engine.processStickAxis(ABS_Y, -boundary - 5).isEmpty());
            const auto right = engine.processStickAxis(ABS_Y, -boundary + 5, &sector);
            QCOMPARE(sector, QString("dpad_right"));
            QCOMPARE(right.first(), (OutputEvent{EV_KEY, KEY_UP, 0}));
        }

        // 左下に倒したまま幅を変えても、下は押したまま、左だけを離して押し直す。
        RemapEngine engine(findDeviceSpec("tartarus-v2-pro"));
        Profile profile;
        engine.processStickAxis(ABS_Y, 30000);
        engine.processStickAxis(ABS_X, -15000);
        profile.diagonalWidth = 15;
        const auto narrow = engine.setProfile(profile);
        QCOMPARE(narrow.size(), 2);
        QCOMPARE(narrow.first(), (OutputEvent{EV_KEY, KEY_LEFT, 0}));
        profile.diagonalWidth = 45;
        const auto wide = engine.setProfile(profile);
        QCOMPARE(wide.size(), 2);
        QCOMPARE(wide.first(), (OutputEvent{EV_KEY, KEY_LEFT, 1}));

        // 8方向は4方向で選んだ幅にかかわらず45度。
        profile.stickMode = "8way";
        profile.diagonalWidth = 15;
        engine.setProfile(profile);
        engine.processStickAxis(ABS_Y, 30000);
        QString sector;
        engine.processStickAxis(ABS_X, -15000, &sector);
        QCOMPARE(sector, QString("dpad_down_left"));
    }

    void hypershiftSwitchesLayersWhileHeld() {
        using namespace omapse;
        const auto *naga = findDeviceSpec("naga-v3-pro");
        const uint32_t rightSide = kCodeVendorButton + 0x59;
        // 右側面のボタンは、既定でHypershift。ホイールの回転やViperの底面のように、押している間を検出できない入力は
        // Hypershiftのボタンにできない。
        QCOMPARE(findControl(*naga, "right_side")->defaultOutput, kCodeHypershift);
        QVERIFY(controlCanBeHeld(*findControl(*naga, "right_side")));
        QVERIFY(controlCanBeHeld(*findControl(*naga, "tilt_left")));
        QVERIFY(!controlCanBeHeld(*findControl(*naga, "scroll_up")));
        QVERIFY(!controlCanBeHeld(*findControl(*findDeviceSpec("viper-v3-pro"), "dpi")));
        QVERIFY(!controlCanBeHeld(*findControl(*findDeviceSpec("tartarus-v2-pro"), "dpad_up")));

        Profile profile;
        profile.bindings.insert("p12_1", {ActionKind::KeyCombo, {}, "KEY_F15"});
        profile.hypershiftBindings.insert("p12_1", {ActionKind::KeyCombo, {"Ctrl"}, "KEY_C"});
        profile.hypershiftBindings.insert("p12_2", {ActionKind::Disabled, {}, {}});
        profile.hypershiftBindings.insert("left", {ActionKind::KeyCombo, {}, "DPI_NEXT"});
        profile.hypershiftBindings.insert("scroll_up", {ActionKind::KeyCombo, {}, "KEY_F17"});
        QVERIFY(profile.isHypershiftButton(*findControl(*naga, "right_side")));
        QVERIFY(!profile.isHypershiftButton(*findControl(*naga, "left")));
        // 保存して読み直しても、Hypershiftレイヤーの割り当てが残る。
        const Profile reloaded = Profile::fromJson(profile.toJson());
        QCOMPARE(reloaded.hypershiftBindings, profile.hypershiftBindings);
        QVERIFY(!Profile().toJson().contains("hypershiftBindings"));

        RemapEngine engine(naga);
        engine.setProfile(profile, "12");
        QString ctrlId;
        uint32_t action = 0;
        // 押していない間は、標準レイヤーの割り当て。
        QCOMPARE(engine.processKey(KEY_1, 1)[0], (OutputEvent{EV_KEY, KEY_F15, 1}));
        QCOMPARE(engine.processKey(KEY_1, 0)[0], (OutputEvent{EV_KEY, KEY_F15, 0}));
        QCOMPARE(engine.processRel(REL_WHEEL, 1)[0], (OutputEvent{EV_REL, REL_WHEEL, 1}));

        // Hypershiftのボタンは何も出さず、機器の設定を変える動作としても知らせない。
        QVERIFY(engine.processKey(rightSide, 1, &ctrlId, &action).isEmpty());
        QCOMPARE(ctrlId, QString("right_side"));
        QCOMPARE(action, uint32_t(0));
        // 押している間は、Hypershiftレイヤーの割り当て。割り当てのない入力は、標準レイヤーと同じ。
        const auto shifted = engine.processKey(KEY_1, 1);
        QCOMPARE(shifted[0], (OutputEvent{EV_KEY, KEY_LEFTCTRL, 1}));
        QCOMPARE(shifted[1], (OutputEvent{EV_KEY, KEY_C, 1}));
        QVERIFY(engine.processKey(KEY_2, 1).isEmpty());
        QVERIFY(engine.processKey(KEY_2, 0).isEmpty());
        QCOMPARE(engine.processKey(KEY_3, 1)[0], (OutputEvent{EV_KEY, KEY_3, 1}));
        QCOMPARE(engine.processKey(KEY_3, 0)[0], (OutputEvent{EV_KEY, KEY_3, 0}));
        // DPIの切り替えも、ホイールの回転も、レイヤーごとに決まる。
        QVERIFY(engine.processKey(BTN_LEFT, 1, &ctrlId, &action).isEmpty());
        QCOMPARE(action, kCodeDpiNext);
        QVERIFY(engine.processKey(BTN_LEFT, 0).isEmpty());
        QCOMPARE(engine.processRel(REL_WHEEL, 1)[0], (OutputEvent{EV_KEY, KEY_F17, 1}));
        // Hypershiftを先に離しても、押したときのキーを離す。その後は標準レイヤーに戻る。
        QVERIFY(engine.processKey(rightSide, 0).isEmpty());
        const auto released = engine.processKey(KEY_1, 0);
        QCOMPARE(released[0], (OutputEvent{EV_KEY, KEY_C, 0}));
        QCOMPARE(released[1], (OutputEvent{EV_KEY, KEY_LEFTCTRL, 0}));
        QCOMPARE(engine.processKey(KEY_1, 1)[0], (OutputEvent{EV_KEY, KEY_F15, 1}));
        QCOMPARE(engine.processKey(KEY_1, 0)[0], (OutputEvent{EV_KEY, KEY_F15, 0}));
        QCOMPARE(engine.processKey(BTN_LEFT, 1, &ctrlId, &action)[0], (OutputEvent{EV_KEY, BTN_LEFT, 1}));
        QCOMPARE(action, uint32_t(0));
        engine.processKey(BTN_LEFT, 0);

        // 押している間にプロファイルが切り替わっても、離すまでHypershiftは続く。
        Profile other;
        other.hypershiftBindings.insert("p12_1", {ActionKind::KeyCombo, {}, "KEY_F19"});
        engine.processKey(rightSide, 1);
        engine.setProfile(other, "12");
        QCOMPARE(engine.processKey(KEY_1, 1)[0], (OutputEvent{EV_KEY, KEY_F19, 1}));
        QCOMPARE(engine.processKey(KEY_1, 0)[0], (OutputEvent{EV_KEY, KEY_F19, 0}));
        engine.processKey(rightSide, 0);
        QCOMPARE(engine.processKey(KEY_1, 1)[0], (OutputEvent{EV_KEY, KEY_1, 1}));
        QCOMPARE(engine.processKey(KEY_1, 0)[0], (OutputEvent{EV_KEY, KEY_1, 0}));

        // Hypershiftは、ほかのボタンにも割り当てられる。どれかを押している間は有効で、Hypershiftレイヤーに
        // 自分の割り当てがあっても、Hypershiftのボタンのまま。別のキーを割り当てた右側面は、そのキーになる。
        Profile two;
        two.bindings.insert("tilt_left", {ActionKind::KeyCombo, {}, "HYPERSHIFT"});
        two.bindings.insert("tilt_right", {ActionKind::KeyCombo, {}, "HYPERSHIFT"});
        two.bindings.insert("right_side", {ActionKind::KeyCombo, {}, "KEY_F20"});
        two.hypershiftBindings.insert("tilt_right", {ActionKind::KeyCombo, {}, "KEY_F21"});
        two.hypershiftBindings.insert("p12_1", {ActionKind::KeyCombo, {}, "KEY_F19"});
        engine.setProfile(two, "12");
        QCOMPARE(engine.processKey(rightSide, 1)[0], (OutputEvent{EV_KEY, KEY_F20, 1}));
        QCOMPARE(engine.processKey(rightSide, 0)[0], (OutputEvent{EV_KEY, KEY_F20, 0}));
        QVERIFY(engine.processKey(kCodeTiltLeft, 1).isEmpty());
        QVERIFY(engine.processKey(kCodeTiltRight, 1).isEmpty());
        QVERIFY(engine.processKey(kCodeTiltLeft, 0).isEmpty());
        QCOMPARE(engine.processKey(KEY_1, 1)[0], (OutputEvent{EV_KEY, KEY_F19, 1}));
        QCOMPARE(engine.processKey(KEY_1, 0)[0], (OutputEvent{EV_KEY, KEY_F19, 0}));
        // 押したままのキーをまとめて離すと、Hypershiftも解ける。
        QVERIFY(engine.releaseAll().isEmpty());
        QCOMPARE(engine.processKey(KEY_1, 1)[0], (OutputEvent{EV_KEY, KEY_1, 1}));
        QCOMPARE(engine.processKey(KEY_1, 0)[0], (OutputEvent{EV_KEY, KEY_1, 0}));

        // スティックは、倒している向きはそのまま保ち、向きが変わった時点のレイヤーを使う。
        RemapEngine tartarus(findDeviceSpec("tartarus-v2-pro"));
        Profile stick;
        stick.bindings.insert("thumb_1", {ActionKind::KeyCombo, {}, "HYPERSHIFT"});
        stick.bindings.insert("dpad_up", {ActionKind::KeyCombo, {}, "KEY_W"});
        stick.hypershiftBindings.insert("dpad_up", {ActionKind::KeyCombo, {}, "KEY_I"});
        tartarus.setProfile(stick);
        QCOMPARE(tartarus.processStickAxis(ABS_Y, -30000)[0], (OutputEvent{EV_KEY, KEY_W, 1}));
        QVERIFY(tartarus.processKey(kCodeVendorButton + 0x01, 1).isEmpty());
        QCOMPARE(tartarus.processStickAxis(ABS_Y, 0)[0], (OutputEvent{EV_KEY, KEY_W, 0}));
        QCOMPARE(tartarus.processStickAxis(ABS_Y, -30000)[0], (OutputEvent{EV_KEY, KEY_I, 1}));
        QVERIFY(tartarus.processKey(kCodeVendorButton + 0x01, 0).isEmpty());
        QCOMPARE(tartarus.processStickAxis(ABS_Y, 0)[0], (OutputEvent{EV_KEY, KEY_I, 0}));
    }

    void backendEditsTheHypershiftLayer() {
        using namespace omapse;
        QTemporaryDir dir;
        Backend backend(dir.filePath("config.json"), Backend::Mode::Detached);
        const auto row = [&](const QString &id) {
            const QVariantList rows = backend.controls();
            for (const QVariant &value : rows) {
                if (value.toMap().value("id").toString() == id)
                    return value.toMap();
            }
            return QVariantMap();
        };
        const auto offersHypershift = [&] {
            const QVariantList options = backend.keyOptions();
            for (const QVariant &value : options) {
                if (value.toMap().value("token").toString() == "HYPERSHIFT")
                    return true;
            }
            return false;
        };
        const auto profile = [&] {
            return *AppConfig::load(dir.filePath("config.json")).devices["naga-v3-pro"].defaultProfile();
        };

        backend.selectDevice("naga-v3-pro");
        backend.setSidePlate("12");
        QVERIFY(backend.hasHypershiftButton());
        QCOMPARE(row("right_side").value("bindingText").toString(), QString("Hypershift"));

        // 標準レイヤーの割り当て。Hypershiftは、押している間を検出できる入力にだけ出る。
        backend.selectControl("p12_1");
        QVERIFY(offersHypershift());
        backend.setBindingKeyCombo({}, "KEY_F15");
        backend.selectControl("scroll_up");
        QVERIFY(!offersHypershift());
        backend.setBindingKeyCombo({}, "HYPERSHIFT");
        QVERIFY(!profile().bindings.contains("scroll_up"));

        // Hypershiftレイヤーでは、割り当てのない入力は標準レイヤーの動作を表示し、Hypershiftのボタン自身は変えられない。
        backend.setHypershiftLayer(true);
        QVERIFY(row("p12_1").value("inherited").toBool());
        QCOMPARE(row("p12_1").value("bindingText").toString(), QString("F15"));
        QCOMPARE(row("p12_1").value("kind").toString(), QString("default"));
        QVERIFY(row("right_side").value("locked").toBool());
        backend.selectControl("right_side");
        backend.setBindingKeyCombo({}, "KEY_F16");
        backend.setBindingDisabled();
        QVERIFY(profile().hypershiftBindings.isEmpty());

        // 割り当ては、表示中のレイヤーに入る。Hypershiftレイヤーでは、Hypershiftは選べない。
        backend.selectControl("p12_1");
        QVERIFY(!offersHypershift());
        backend.setBindingKeyCombo({}, "HYPERSHIFT");
        QVERIFY(profile().hypershiftBindings.isEmpty());
        backend.setBindingKeyCombo({"Ctrl"}, "KEY_C");
        QCOMPARE(profile().hypershiftBindings.value("p12_1"), (BindingAction{ActionKind::KeyCombo, {"Ctrl"}, "KEY_C"}));
        QCOMPARE(profile().bindings.value("p12_1").key, QString("KEY_F15"));
        QVERIFY(!row("p12_1").value("inherited").toBool());
        QCOMPARE(row("p12_1").value("bindingText").toString(), QString("Ctrl+C"));
        QCOMPARE(backend.selectedControl().value("defaultLabel").toString(), QString("F15"));
        QCOMPARE(backend.remappedCount(), 2);
        backend.selectControl("p12_2");
        backend.setBindingDisabled();
        QCOMPARE(profile().hypershiftBindings.value("p12_2").kind, ActionKind::Disabled);
        backend.setBindingDefault();
        QVERIFY(!profile().hypershiftBindings.contains("p12_2"));

        // 標準レイヤーの表示には、Hypershiftを押している間の動作を添える。
        backend.setHypershiftLayer(false);
        backend.selectControl("p12_1");
        QCOMPARE(backend.selectedControl().value("bindingText").toString(), QString("F15"));
        QCOMPARE(backend.selectedControl().value("hypershiftText").toString(), QString("Ctrl+C"));
        backend.selectControl("p12_2");
        QVERIFY(backend.selectedControl().value("hypershiftText").toString().isEmpty());

        // Hypershiftのボタンにした入力は、Hypershiftレイヤーの割り当てを失う。右側面に別のキーを割り当てても、
        // ほかにHypershiftのボタンがあればレイヤーは使える。
        backend.selectControl("p12_1");
        backend.setBindingKeyCombo({"Ctrl"}, "HYPERSHIFT");
        QCOMPARE(profile().bindings.value("p12_1"), (BindingAction{ActionKind::KeyCombo, {}, "HYPERSHIFT"}));
        QVERIFY(!profile().hypershiftBindings.contains("p12_1"));
        backend.selectControl("right_side");
        backend.setBindingKeyCombo({}, "KEY_F20");
        QVERIFY(backend.hasHypershiftButton());
        backend.selectControl("p12_1");
        backend.setBindingDefault();
        QVERIFY(!backend.hasHypershiftButton());

        // 割り当ての初期化は、両方のレイヤーを消す。機器を選び直すと、標準レイヤーの表示に戻る。
        backend.setHypershiftLayer(true);
        backend.selectControl("p12_3");
        backend.setBindingKeyCombo({}, "KEY_F19");
        backend.resetProfileBindings();
        QVERIFY(profile().bindings.isEmpty());
        QVERIFY(profile().hypershiftBindings.isEmpty());
        backend.selectDevice("viper-v3-pro");
        QVERIFY(!backend.hypershiftLayer());
        QVERIFY(!backend.hasHypershiftButton());
        backend.selectControl("dpi");
        QVERIFY(!offersHypershift());
        backend.selectControl("side_back");
        QVERIFY(offersHypershift());

        // キーボードでは、Hypershiftレイヤーに、機器に組み込みの組み合わせを表示する。
        backend.selectDevice("blackwidow-v4-75");
        backend.selectControl("key_p");
        QCOMPARE(backend.selectedControl().value("hypershiftText").toString(), QString("Print Screen"));
        backend.setHypershiftLayer(true);
        QCOMPARE(row("key_p").value("bindingText").toString(), QString("Print Screen"));
        QCOMPARE(row("fn").value("bindingText").toString(), QString("Hypershift"));
        QVERIFY(row("fn").value("locked").toBool());
    }

    void deviceCommandsMatchTheHardware() {
        using namespace omapse;
        // 実機に送って成功した命令と同じ並び。
        QCOMPARE(buildRazerReport(deviceModeCommand(true)).left(10), QByteArray::fromHex("001f000000020004" "0300"));
        QCOMPARE(buildRazerReport(deviceModeCommand(false)).left(10), QByteArray::fromHex("001f000000020004" "0000"));
        QCOMPARE(buildRazerReport(stickDirectionCommand(true)).left(10), QByteArray::fromHex("001f000000020245" "0101"));
        // 出力先の値は、00が右スティック、01が左スティック。
        QCOMPARE(buildRazerReport(stickOutputCommand(true)).left(10), QByteArray::fromHex("001f000000020244" "0100"));
        QCOMPARE(buildRazerReport(stickOutputCommand(false)).left(10), QByteArray::fromHex("001f000000020244" "0101"));
        // 読んだ値は、同じ項目へそのまま書き戻す。
        QCOMPARE(buildRazerReport(stickDirectionQuery()).left(10), QByteArray::fromHex("001f0000000202c5" "0100"));
        QCOMPARE(buildRazerReport(stickRestoreCommand(stickOutputQuery(), 1)), buildRazerReport(stickOutputCommand(false)));

        // サイドパネルの種類は、実機が返した値で見分ける。
        QCOMPARE(buildRazerReport(sidePanelQuery()).left(9), QByteArray::fromHex("001f0000000100b9" "00"));
        QCOMPARE(sidePlateFromPanelType(0x03), QString("12"));
        QCOMPARE(sidePlateFromPanelType(0x04), QString("6"));
        QCOMPARE(sidePlateFromPanelType(0x01), QString("2"));
        QCOMPARE(sidePlateFromPanelType(0x00), QString("none"));
        QVERIFY(sidePlateFromPanelType(0x02).isEmpty());

        // DPIのステージ。読み取りの応答はステージの番号が1から、書き込みは0から始まる。有効なステージはどちらも1から。
        QCOMPARE(buildRazerReport(dpiStagesQuery()).left(9), QByteArray::fromHex("001f000000500486" "01"));
        const auto stages = parseDpiStages(
            QByteArray::fromHex("010203" "01032003200000" "0204b004b00000" "03064006400000").leftJustified(0x50, '\0'));
        QVERIFY(stages.has_value());
        QCOMPARE(stages->active, 1);
        QCOMPARE(stages->stages, (QList<QPair<uint16_t, uint16_t>>{{800, 800}, {1200, 1200}, {1600, 1600}}));
        QCOMPARE(buildRazerReport(dpiStagesCommand(*stages)).left(8 + 24),
                 QByteArray::fromHex("001f000000180406" "010203" "00032003200000" "0104b004b00000" "02064006400000"));
        // Synapseが5段階を書いたときと同じ並び。
        const DpiStages five{{{400, 400}, {800, 800}, {1600, 1600}, {3200, 3200}, {6400, 6400}}, 2};
        QCOMPARE(buildRazerReport(dpiStagesCommand(five)).mid(5, 3 + 0x26),
                 QByteArray::fromHex("260406" "010305" "00019001900000" "01032003200000" "02064006400000" "030c800c800000"
                                     "04190019000000"));
        // ステージ数や有効なステージが合わない応答は読まない。
        QVERIFY(!parseDpiStages(QByteArray::fromHex("010000")).has_value());
        QVERIFY(!parseDpiStages(QByteArray::fromHex("010402" "01032003200000" "0204b004b00000")).has_value());
        QVERIFY(!parseDpiStages(QByteArray::fromHex("010103" "01032003200000")).has_value());
    }

    void dpiButtonsAskForAStageChange() {
        using namespace omapse;
        QString ctrlId;
        uint32_t action = 0;

        // Viperの底面ボタンは、割り当てがなければ次のステージへの切り替えを知らせ、キーは出さない。
        RemapEngine viper(findDeviceSpec("viper-v3-pro"));
        viper.setProfile({});
        QVERIFY(viper.processKey(kCodeVendorButton + 0x52, 1, &ctrlId, &action).isEmpty());
        QCOMPARE(ctrlId, QString("dpi"));
        QCOMPARE(action, kCodeDpiNext);
        QVERIFY(viper.processKey(kCodeVendorButton + 0x52, 0, &ctrlId, &action).isEmpty());
        QCOMPARE(action, uint32_t(0));
        // ほかの入力は切り替えを知らせない。
        QCOMPARE(viper.processKey(BTN_LEFT, 1, nullptr, &action)[0], (OutputEvent{EV_KEY, BTN_LEFT, 1}));
        QCOMPARE(action, uint32_t(0));
        viper.processKey(BTN_LEFT, 0);

        // Nagaは、左ボタンの外側の前が上げる、後ろが下げる。
        RemapEngine naga(findDeviceSpec("naga-v3-pro"));
        naga.setProfile({}, "12");
        QVERIFY(naga.processKey(kCodeVendorButton + 0x20, 1, nullptr, &action).isEmpty());
        QCOMPARE(action, kCodeDpiUp);
        naga.processKey(kCodeVendorButton + 0x20, 0);
        QVERIFY(naga.processKey(kCodeVendorButton + 0x21, 1, nullptr, &action).isEmpty());
        QCOMPARE(action, kCodeDpiDown);
        naga.processKey(kCodeVendorButton + 0x21, 0);

        // 切り替えは、ほかのボタンやホイールにも割り当てられる。キーを割り当てるか無効にしたボタンは切り替えない。
        Profile custom;
        custom.bindings.insert("side_front", {ActionKind::KeyCombo, {}, "DPI_UP"});
        custom.bindings.insert("scroll_down", {ActionKind::KeyCombo, {}, "DPI_DOWN"});
        custom.bindings.insert("dpi", {ActionKind::KeyCombo, {}, "KEY_F13"});
        viper.setProfile(custom);
        QVERIFY(viper.processKey(BTN_EXTRA, 1, nullptr, &action).isEmpty());
        QCOMPARE(action, kCodeDpiUp);
        QVERIFY(viper.processKey(BTN_EXTRA, 0, nullptr, &action).isEmpty());
        QVERIFY(viper.processRel(REL_WHEEL, -1, &ctrlId, &action).isEmpty());
        QCOMPARE(ctrlId, QString("scroll_down"));
        QCOMPARE(action, kCodeDpiDown);
        QVERIFY(viper.processRel(REL_WHEEL_HI_RES, -120, nullptr, &action).isEmpty());
        QCOMPARE(action, uint32_t(0));
        QCOMPARE(viper.processKey(kCodeVendorButton + 0x52, 1, nullptr, &action)[0], (OutputEvent{EV_KEY, KEY_F13, 1}));
        QCOMPARE(action, uint32_t(0));
        viper.processKey(kCodeVendorButton + 0x52, 0);
        Profile disabled;
        disabled.bindings.insert("dpi", {ActionKind::Disabled, {}, {}});
        viper.setProfile(disabled);
        QVERIFY(viper.processKey(kCodeVendorButton + 0x52, 1, nullptr, &action).isEmpty());
        QCOMPARE(action, uint32_t(0));
        viper.processKey(kCodeVendorButton + 0x52, 0);
    }

    void backendKeepsDpiStagesPerProfile() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("config.json"), Backend::Mode::Detached);
        // キーパッドとキーボードにはDPIがなく、切り替えの動作も選べない。
        QCOMPARE(backend.dpiMax(), 0);
        auto hasOption = [&](const QString &token) {
            for (const QVariant &option : backend.keyOptions()) {
                if (option.toMap().value("token").toString() == token)
                    return true;
            }
            return false;
        };
        QVERIFY(!hasOption("DPI_NEXT"));
        QVERIFY(!backend.addDpiStage(800));

        backend.selectDevice("viper-v3-pro");
        QCOMPARE(backend.dpiMax(), 30000);
        QVERIFY(hasOption("DPI_NEXT"));
        QVERIFY(backend.dpiStages().isEmpty());
        // ステージがない間は、切り替えの入力が来ても何もしない。
        backend.handleDpiAction("viper-v3-pro", omapse::kCodeDpiNext);
        QVERIFY(backend.dpiStages().isEmpty());

        // 機器が持っていたステージを取り込む。有効なステージは同じDPIを指す。
        backend.importDpiStages("viper-v3-pro", "default", {1600, 800, 1200}, 2);
        QCOMPARE(backend.dpiStages(), (QVariantList{800, 1200, 1600}));
        QCOMPARE(backend.dpiStage(), 1);
        // すでにステージがあれば、取り込みで上書きしない。
        backend.importDpiStages("viper-v3-pro", "default", {400}, 0);
        QCOMPARE(backend.dpiStages().size(), 3);

        // 足すと低い順に並び、有効なステージのDPIは変わらない。
        QVERIFY(backend.addDpiStage(400));
        QCOMPARE(backend.dpiStages(), (QVariantList{400, 800, 1200, 1600}));
        QCOMPARE(backend.dpiStage(), 2);
        QVERIFY(!backend.addDpiStage(400));
        QVERIFY(!backend.addDpiStage(50));
        QVERIFY(!backend.addDpiStage(30001));
        QVERIFY(backend.addDpiStage(30000));
        QVERIFY(!backend.addDpiStage(3200));
        backend.removeDpiStage(4);
        backend.removeDpiStage(0);
        QCOMPARE(backend.dpiStages(), (QVariantList{800, 1200, 1600}));
        QCOMPARE(backend.dpiStage(), 1);

        // 次のステージは一周し、上げ下げは端で止まる。
        backend.handleDpiAction("viper-v3-pro", omapse::kCodeDpiNext);
        QCOMPARE(backend.dpiStage(), 2);
        backend.handleDpiAction("viper-v3-pro", omapse::kCodeDpiUp);
        QCOMPARE(backend.dpiStage(), 2);
        backend.handleDpiAction("viper-v3-pro", omapse::kCodeDpiNext);
        QCOMPARE(backend.dpiStage(), 0);
        backend.handleDpiAction("viper-v3-pro", omapse::kCodeDpiDown);
        QCOMPARE(backend.dpiStage(), 0);
        backend.selectDpiStage(1);
        QCOMPARE(backend.dpiStage(), 1);

        // 最後の1つは消せない。
        backend.removeDpiStage(2);
        backend.removeDpiStage(1);
        QCOMPARE(backend.dpiStages(), (QVariantList{800}));
        backend.removeDpiStage(0);
        QCOMPARE(backend.dpiStages(), (QVariantList{800}));
        QCOMPARE(backend.dpiStage(), 0);

        // 切り替えの動作は修飾キーと組み合わせない。設定はファイルに残る。
        backend.selectControl("side_front");
        backend.setBindingKeyCombo({"Ctrl"}, "DPI_UP");
        QCOMPARE(backend.selectedControl().value("bindingText").toString(), QString("DPI +"));
        const omapse::AppConfig saved = omapse::AppConfig::load(dir.filePath("config.json"));
        QCOMPARE(saved.devices["viper-v3-pro"].defaultProfile()->dpiStages, (QList<int>{800}));
        QVERIFY(saved.devices["viper-v3-pro"].defaultProfile()->bindings["side_front"].modifiers.isEmpty());
    }

    void sysfsScannerFiltersJoystickNodes() {
        using namespace omapse;
        QTemporaryDir dir;
        auto makeNode = [&](const QString &ev, const QByteArray &vid, const QByteArray &pid, const QByteArray &name,
                            const QByteArray &evCap, const QByteArray &relCap) {
            const QString base = dir.filePath("sys/" + ev + "/device");
            QVERIFY(QDir().mkpath(base + "/id"));
            QVERIFY(QDir().mkpath(base + "/capabilities"));
            QVERIFY(write(base + "/id/vendor", vid + "\n"));
            QVERIFY(write(base + "/id/product", pid + "\n"));
            QVERIFY(write(base + "/name", name + "\n"));
            QVERIFY(write(base + "/capabilities/ev", evCap + "\n"));
            QVERIFY(write(base + "/capabilities/rel", relCap + "\n"));
        };
        // 実機のTartarus V2 Proが持つ、キーボード・マウス・仮想Xboxジョイスティックのノード。
        makeNode("event14", "1532", "02eb", "Razer Razer Tartarus V2 Pro Keyboard", "12001f", "1040");
        makeNode("event15", "1532", "02eb", "Razer Razer Tartarus V2 Pro Mouse", "17", "903");
        makeNode("event25", "1532", "02eb", "Generic X-Box pad", "20000b", "0");
        // Viper V3 Proのマウスのノード。
        makeNode("event4", "1532", "00c1", "Razer Razer Viper V3 Pro", "17", "903");

        // Mouse Dock Pro: 入力ノードと、インターフェースごとのhidraw。
        makeNode("event19", "1532", "00a4", "Razer Razer Mouse Dock Pro", "17", "903");
        makeNode("event20", "1532", "00a4", "Razer Razer Mouse Dock Pro Keyboard", "12001f", "1040");
        auto makeHidraw = [&](const QString &name, const QByteArray &hidId, const QByteArray &interface) {
            const QString base = dir.filePath("sys/hidraw/" + name);
            QVERIFY(QDir().mkpath(base + "/device"));
            QVERIFY(write(base + "/device/uevent", "DRIVER=hid-generic\nHID_ID=" + hidId + "\n"));
            QVERIFY(write(base + "/bInterfaceNumber", interface + "\n"));
        };
        makeHidraw("hidraw3", "0003:00001532:000002EB", "03");
        makeHidraw("hidraw4", "0003:00001532:000000A4", "01");
        makeHidraw("hidraw5", "0003:00001532:000000A4", "00");
        // 読めるノードと読めないノードを区別する。event4だけ実体を置く。
        QVERIFY(QDir().mkpath(dir.filePath("dev")));
        QVERIFY(write(dir.filePath("dev/event4"), ""));

        const ScanResult scan = EvdevRunner::scanSysfs(dir.filePath("sys"), dir.filePath("dev"),
                                                       dir.filePath("sys/hidraw"), dir.filePath("dev"));
        const auto &found = scan.devices;
        QVERIFY(found.contains("tartarus-v2-pro"));
        QVERIFY(found.contains("viper-v3-pro"));
        QCOMPARE(found["tartarus-v2-pro"].eventPaths.size(), 2);
        QVERIFY(!found["tartarus-v2-pro"].eventPaths.contains(dir.filePath("dev/event25")));
        // ゲームパッドのノードは、読めるときだけスティックの軸の読み取りに使う。
        QVERIFY(found["tartarus-v2-pro"].stickPath.isEmpty());
        QCOMPARE(found["tartarus-v2-pro"].hidrawPaths, (QMap<int, QString>{{3, dir.filePath("dev/hidraw3")}}));
        QVERIFY(found["tartarus-v2-pro"].unreadablePaths.contains(dir.filePath("dev/hidraw3")));
        QCOMPARE(found["tartarus-v2-pro"].link, DeviceLink::Wired);
        QVERIFY(!found["tartarus-v2-pro"].readable());
        QCOMPARE(found["viper-v3-pro"].link, DeviceLink::Receiver);
        QVERIFY(found["viper-v3-pro"].readable());

        // Dockのノードは、問い合わせるまでどの機器にも入れない。
        QVERIFY(!found.contains("naga-v3-pro"));
        QCOMPARE(scan.dock.eventPaths, (QStringList{dir.filePath("dev/event19"), dir.filePath("dev/event20")}));
        QCOMPARE(scan.dock.hidrawPath, dir.filePath("dev/hidraw5"));

        // 登録枠のうち、対応機種で応答中のものを選ぶ。
        const QList<DockSlot> paired{{0x00ab, true}, {0x00c1, false}, {0x00e8, true}};
        const DockSlot *slot = EvdevRunner::chooseDockSlot(paired);
        QVERIFY(slot);
        QCOMPARE(slot->productId, uint16_t(0x00e8));
        QCOMPARE(EvdevRunner::chooseDockSlot({{0x00c1, false}})->productId, uint16_t(0x00c1));
        QVERIFY(!EvdevRunner::chooseDockSlot({{0x00ab, true}}));

        const auto docked = EvdevRunner::withDockedMouse(scan, {0x00e8, false});
        QCOMPARE(docked["naga-v3-pro"].link, DeviceLink::Dock);
        QVERIFY(!docked["naga-v3-pro"].mouseAvailable);
        QCOMPARE(docked["naga-v3-pro"].eventPaths, scan.dock.eventPaths);
        // Dock経由のマウスには、Dockのhidrawで命令を送る。
        QCOMPARE(docked["naga-v3-pro"].hidrawPaths.value(0), dir.filePath("dev/hidraw5"));
        QVERIFY(!docked["naga-v3-pro"].readable());

        // 自分のレシーバーでも見えている機器は、レシーバーの扱いのまま、Dockのノードも加わる。
        const auto both = EvdevRunner::withDockedMouse(scan, {0x00c1, true});
        QCOMPARE(both["viper-v3-pro"].link, DeviceLink::Receiver);
        QCOMPARE(both["viper-v3-pro"].eventPaths.size(), 3);
        QVERIFY(!both["viper-v3-pro"].readable());
    }

    void dockSlotQueryMatchesTheHardware() {
        using namespace omapse;
        const QByteArray query = buildDockSlotQuery();
        QCOMPARE(query.size(), 90);
        QCOMPARE(query.left(8), QByteArray::fromHex("003f0000001f00bf"));
        QCOMPARE(query.mid(88), QByteArray::fromHex("a000"));

        // 実機（Naga V3 Proを登録したMouse Dock Pro）が返した応答。
        QByteArray response = QByteArray::fromHex("023f0000001f00bf" "020000e800ffff").leftJustified(90, '\0');
        const DockQueryResult away = parseDockSlotResponse(response);
        QVERIFY2(away.error.isEmpty(), qPrintable(away.error));
        QCOMPARE(away.paired, (QList<DockSlot>{{0x00e8, false}}));

        response[9] = 1;
        QCOMPARE(parseDockSlotResponse(response).paired, (QList<DockSlot>{{0x00e8, true}}));

        // 失敗の応答、途中で切れた枠の一覧、長さ違いはエラーにする。
        response[0] = 3;
        QVERIFY(!parseDockSlotResponse(response).error.isEmpty());
        response[0] = 2;
        response[5] = 3;
        QVERIFY(!parseDockSlotResponse(response).error.isEmpty());
        QVERIFY(!parseDockSlotResponse(response.left(64)).error.isEmpty());
    }

    void onboardCommandsMatchTheHardware() {
        using namespace omapse;
        // Synapseと実機（Dock経由のNaga V3 Pro）のやり取りを記録したもの。
        const QByteArray request = QByteArray::fromHex("00000000000a028c033400").leftJustified(88, '\0') + QByteArray::fromHex("b300");
        const QByteArray response = QByteArray::fromHex("02000000000a028c0334000202003000").leftJustified(88, '\0') + QByteArray::fromHex("8300");
        const RazerCommand query = assignmentQuery(0x00, 3, 0x34, 0);
        QCOMPARE(buildRazerReport(query), request);

        const RazerReply reply = parseRazerReply(response, query);
        QVERIFY2(reply.error.isEmpty(), qPrintable(reply.error));
        ButtonAssignment assignment;
        QString error;
        QVERIFY2(parseAssignment(reply.arguments, 3, 0x34, 0, &assignment, &error), qPrintable(error));
        QCOMPARE(assignment, (ButtonAssignment{3, 0x34, 0, 0x02, 2, QByteArray::fromHex("0030000000")}));
        QCOMPARE(assignmentKindName(assignment.kind), QString("key"));

        // 別のボタンへの応答は受け付けない。
        QVERIFY(!parseAssignment(reply.arguments, 3, 0x35, 0, &assignment, &error));

        const QByteArray listRequest = QByteArray::fromHex("0011000000500581").leftJustified(88, '\0') + QByteArray::fromHex("d400");
        const QByteArray listResponse = QByteArray::fromHex("021100000004058105010203").leftJustified(88, '\0') + QByteArray::fromHex("8500");
        QCOMPARE(buildRazerReport(profileListQuery(0x11)), listRequest);
        const RazerReply list = parseRazerReply(listResponse, profileListQuery(0x11));
        QVERIFY2(list.error.isEmpty(), qPrintable(list.error));
        QCOMPARE(parseProfileList(list.arguments), (QList<uint8_t>{1, 2, 3}));

        // 本体が応答しない（04）、別の命令への応答、チェックサムの不一致、長さ違いはエラーにする。
        QByteArray bad = response;
        bad[0] = 4;
        QVERIFY(!parseRazerReply(bad, query).error.isEmpty());
        QVERIFY(!parseRazerReply(response, assignmentQuery(0x01, 3, 0x34, 0)).error.isEmpty());
        QVERIFY(!parseRazerReply(listResponse, query).error.isEmpty());
        bad = response;
        bad[14] = 0x31;
        QVERIFY(!parseRazerReply(bad, query).error.isEmpty());
        QVERIFY(!parseRazerReply(response.left(64), query).error.isEmpty());

        // 割り当てを持つボタンは33個で、IDは重ならない。
        QSet<uint8_t> ids;
        for (const OnboardButton &button : nagaV3ProOnboardButtons())
            ids.insert(button.id);
        QCOMPARE(ids.size(), 33);
    }

    void backendReportsAnUnreadableConfig() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("config.json"), "{ not json"));
        Backend broken(dir.filePath("config.json"), Backend::Mode::Detached);
        QCOMPARE(broken.problems().size(), 1);
        QVERIFY(broken.problems().first().startsWith("Could not read config: "));

        Backend fine(dir.filePath("missing.json"), Backend::Mode::Detached);
        QVERIFY(fine.problems().isEmpty());
        QVERIFY(fine.permissionOk());
    }

    void keyLabelsFollowTheKeyboardLayout() {
        using namespace omapse;
        const auto key = [](const char *token) { return *findKeyByToken(token); };
        bool shifted = false;

        // US配列: 記号は刻印どおり。Shiftで出る記号は別に持ち、大文字は持たない。
        const KeyLabels us{KeyboardLayout()};
        QCOMPARE(us.label(key("KEY_EQUAL")), QString("="));
        QCOMPARE(us.label(key("KEY_A")), QString("A"));
        QCOMPARE(us.shiftedLabel(key("KEY_1")), QString("!"));
        QCOMPARE(us.shiftedLabel(key("KEY_A")), QString());
        QCOMPARE(us.label(key("KEY_KP1")), QString("Num 1"));
        QCOMPARE(us.tokenForCharacter(U'!', true, &shifted)->token, QString("KEY_1"));
        QVERIFY(shifted);
        QCOMPARE(us.tokenForCharacter(U'A', true, &shifted)->token, QString("KEY_A"));
        QVERIFY(!shifted);
        QCOMPARE(us.formatKeyCombo({"Shift", "Ctrl"}, "KEY_EQUAL"), QString("Ctrl+Shift+="));
        // 右側の修飾キーは"R"を付けて表示し、設定に保存しても左右が残る。
        const BindingAction rightAlt{ActionKind::KeyCombo, {"RAlt", "Ctrl"}, "KEY_N"};
        QCOMPARE(rightAlt.displayText(us), QString("Ctrl+RAlt+N"));
        QCOMPARE(BindingAction::fromJson(rightAlt.toJson()).modifiers, QStringList({"Ctrl", "RAlt"}));

        // 日本語配列: 同じキーが別の文字を出す。同じ文字を出す2つのキーは、US配列での名前で見分ける。
        KeyboardLayout japanese;
        japanese.layout = "jp";
        const KeyLabels jp(japanese);
        QCOMPARE(jp.label(key("KEY_EQUAL")), QString("^"));
        QCOMPARE(jp.label(key("KEY_LEFTBRACE")), QString("@"));
        QCOMPARE(jp.label(key("KEY_RIGHTBRACE")), QString("["));
        QCOMPARE(jp.label(key("KEY_APOSTROPHE")), QString(":"));
        QCOMPARE(jp.label(key("KEY_GRAVE")), QString("Zenkaku Hankaku"));
        QCOMPARE(jp.label(key("KEY_YEN")), QString("\\ (Yen)"));
        QCOMPARE(jp.label(key("KEY_RO")), QString("\\ (Ro)"));
        QCOMPARE(jp.shiftedLabel(key("KEY_RO")), QString("_"));
        QCOMPARE(jp.shiftedLabel(key("KEY_2")), QString("\""));
        QCOMPARE(jp.tokenForCharacter(U'^', false, &shifted)->token, QString("KEY_EQUAL"));
        QVERIFY(!shifted);
        QCOMPARE(jp.tokenForCharacter(U'[', false, &shifted)->token, QString("KEY_RIGHTBRACE"));
        QCOMPARE(jp.tokenForCharacter(U'=', false, &shifted)->token, QString("KEY_MINUS"));
        QVERIFY(shifted);
        QCOMPARE(jp.formatKeyCombo({"Ctrl"}, "KEY_EQUAL"), QString("Ctrl+^"));
        // 同じ文字をShiftで出すキーが2つあれば、先のキーだけに持たせる。
        QCOMPARE(jp.shiftedLabel(key("KEY_0")), QString("~"));
        QCOMPARE(jp.shiftedLabel(key("KEY_EQUAL")), QString());

        // 複数の配列を並べているときは、今使っている番号の配列。
        KeyboardLayout second;
        second.layout = "us,jp";
        second.index = 1;
        QCOMPARE(KeyLabels(second).label(key("KEY_EQUAL")), QString("^"));

        // 組み立てられない配列では、US配列での名前のまま。
        KeyboardLayout unknown;
        unknown.layout = "no-such-layout";
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Could not build the keyboard layout"));
        const KeyLabels fallback(unknown);
        QCOMPARE(fallback.label(key("KEY_EQUAL")), QString("="));
        QCOMPARE(fallback.shiftedLabel(key("KEY_1")), QString());
        QVERIFY(!fallback.tokenForCharacter(U'=', false, &shifted));
    }

    void backendNamesAndRecordsKeysByTheKeyboardLayout() {
        QTemporaryDir dir, hypr;
        const QString cmd = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{}"));
        // 最後に使ったキーボードの配列を使う。
        QVERIFY(write(hypr.filePath("devices.json"),
                      R"({"keyboards":[{"name":"a","layout":"us","variant":"","options":"","active_layout_index":0,"main":false},
                                       {"name":"b","layout":"jp","variant":"","options":"","active_layout_index":0,"main":true}]})"));
        QLocalServer server;
        QVERIFY(server.listen(hypr.filePath("events.sock")));
        Backend backend(dir.filePath("config.json"), Backend::Mode::Detached, nullptr, cmd, server.fullServerName());
        QTRY_VERIFY(server.hasPendingConnections());
        QLocalSocket *hyprland = server.nextPendingConnection();

        // 一覧の行。tokenとshiftで探す。
        const auto option = [&](const QString &token, bool shift) {
            for (const QVariant &row : backend.keyOptions()) {
                if (row.toMap().value("token").toString() == token && row.toMap().value("shift").toBool() == shift)
                    return row.toMap();
            }
            return QVariantMap();
        };
        QTRY_COMPARE(option("KEY_EQUAL", false).value("label").toString(), QString("^"));
        QCOMPARE(option("KEY_1", true).value("label").toString(), QString("!"));
        QVERIFY(option("KEY_1", false).value("shiftPair").toBool());
        QVERIFY(!option("KEY_A", false).value("shiftPair").toBool());
        QVERIFY(option("KEY_A", true).isEmpty());
        QCOMPARE(option("KEY_KP1", false).value("label").toString(), QString("Num 1"));
        QCOMPARE(option("KEY_SCROLLLOCK", false).value("label").toString(), QString("Scroll Lock"));

        // 押して出た文字から、その文字を出すキーを割り当てる。
        backend.selectControl("k01");
        const auto binding = [&] {
            const QVariantMap control = backend.selectedControl();
            return control.value("modifiers").toStringList().join("+") + ":" + control.value("key").toString() + ":"
                   + control.value("bindingText").toString();
        };
        QVERIFY(backend.captureQtKey(Qt::Key_AsciiCircum, Qt::NoModifier));
        QCOMPARE(binding(), QString(":KEY_EQUAL:^"));
        QVERIFY(backend.captureQtKey(Qt::Key_BracketLeft, Qt::ControlModifier));
        QCOMPARE(binding(), QString("Ctrl:KEY_RIGHTBRACE:Ctrl+["));
        QVERIFY(backend.captureQtKey(Qt::Key_Exclam, Qt::ShiftModifier));
        QCOMPARE(binding(), QString("Shift:KEY_1:Shift+1"));
        QVERIFY(backend.captureQtKey(Qt::Key_T, Qt::ShiftModifier));
        QCOMPARE(binding(), QString("Shift:KEY_T:Shift+T"));
        // テンキーは、同じ文字のキーと区別する。文字を出さないキーは今までどおり。
        QVERIFY(backend.captureQtKey(Qt::Key_1, Qt::KeypadModifier));
        QCOMPARE(binding(), QString(":KEY_KP1:Num 1"));
        QVERIFY(backend.captureQtKey(Qt::Key_Enter, Qt::KeypadModifier));
        QCOMPARE(binding(), QString(":KEY_KPENTER:Num Enter"));
        QVERIFY(backend.captureQtKey(Qt::Key_F5, Qt::NoModifier));
        QCOMPARE(binding(), QString(":KEY_F5:F5"));
        QVERIFY(backend.captureQtKey(Qt::Key_AsciiCircum, Qt::NoModifier));

        // 配列が変わった知らせで問い合わせ直す。割り当てのキーは同じで、表示だけが変わる。
        QVERIFY(write(hypr.filePath("devices.json"),
                      R"({"keyboards":[{"name":"b","layout":"us","variant":"","options":"","active_layout_index":0,"main":true}]})"));
        hyprland->write("activelayout>>b,English (US)\n");
        hyprland->flush();
        QTRY_COMPARE(option("KEY_EQUAL", false).value("label").toString(), QString("="));
        QCOMPARE(binding(), QString(":KEY_EQUAL:="));
    }

    void backendAutoSwitchesProfileOnHyprlandWindowEvent() {
        QTemporaryDir dir, hypr;
        const QString cmd = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), R"({"class":"foot","title":"~"})"));
        QLocalServer server;
        QVERIFY(server.listen(hypr.filePath("events.sock")));

        Backend backend(dir.filePath("config.json"), Backend::Mode::Detached, nullptr, cmd, server.fullServerName());
        QTRY_VERIFY(server.hasPendingConnections());
        QLocalSocket *client = server.nextPendingConnection();
        QTRY_COMPARE(backend.activeWindowClass(), QString("foot"));

        // 新しいプロファイルは編集対象になるが、使用中のプロファイルは変えない。
        const QString browserId = backend.addProfile("Browser", "firefox, chromium");
        QVERIFY(!browserId.isEmpty());
        QCOMPARE(backend.editProfileId(), browserId);
        QCOMPARE(backend.editProfileRules(), QStringList({"firefox", "chromium"}));
        QCOMPARE(backend.inUseProfileId(), QString("default"));

        // フォーカスが移ると使用中のプロファイルだけが変わり、編集対象は変わらない。
        backend.selectProfile("default");
        client->write("activewindow>>firefox,Docs\n");
        client->flush();
        QTRY_COMPARE(backend.activeWindowClass(), QString("firefox"));
        QCOMPARE(backend.inUseProfileId(), browserId);
        QCOMPARE(backend.editProfileId(), QString("default"));

        client->write("activewindow>>foot,Shell\n");
        client->flush();
        QTRY_COMPARE(backend.inUseProfileId(), QString("default"));

        client->write("activewindow>>omapse,Omapse\n");
        client->flush();
        QTRY_COMPARE(backend.activeWindowClass(), QString("omapse"));

        // 開いているアプリは、最近使った順に、アプリごとに1つずつ出す。Omapse自身とクラスのないウィンドウは出さない。
        QVERIFY(write(hypr.filePath("clients.json"),
                      R"([{"class":"chromium","title":"Docs","focusHistoryID":2},
                          {"class":"omapse","title":"Omapse","focusHistoryID":0},
                          {"class":"foot","title":"vim","focusHistoryID":3},
                          {"class":"foot","title":"~","focusHistoryID":1},
                          {"class":"","title":"","focusHistoryID":4}])"));
        QSignalSpy appsChanged(&backend, &Backend::openAppsChanged);
        backend.refreshOpenApps();
        QVERIFY(appsChanged.wait());
        QCOMPARE(backend.openApps().size(), 2);
        QCOMPARE(backend.openApps()[0].toMap().value("appClass").toString(), QString("foot"));
        QCOMPARE(backend.openApps()[0].toMap().value("title").toString(), QString("~"));
        QCOMPARE(backend.openApps()[1].toMap().value("appClass").toString(), QString("chromium"));

        // 連動アプリを足すと、すぐに切り替えの判定に使う。外すと既定へ戻る。
        backend.addProfileRule(browserId, "omapse");
        QCOMPARE(backend.inUseProfileId(), browserId);
        backend.removeProfileRule(browserId, "omapse");
        QCOMPARE(backend.inUseProfileId(), QString("default"));

        // 自動切替をオフにすると、フォーカスでは変わらず、選んだプロファイルを使う。
        backend.setAutoSwitch(false);
        client->write("activewindow>>firefox,Docs\n");
        client->flush();
        QTRY_COMPARE(backend.activeWindowClass(), QString("firefox"));
        QCOMPARE(backend.inUseProfileId(), QString("default"));
        backend.useProfile(browserId);
        QCOMPARE(backend.inUseProfileId(), browserId);

        // 使用中のプロファイルを消すと、既定のプロファイルへ戻る。
        QVERIFY(backend.deleteProfile(browserId));
        QCOMPARE(backend.inUseProfileId(), QString("default"));
        QCOMPARE(backend.editProfileId(), QString("default"));
        QVERIFY(!backend.deleteProfile("default"));
    }

    void backendsFollowEachOthersConfigChanges() {
        // 画面とデーモンは同じ設定ファイルを読み書きする。相手の保存は読み直し、自分の保存では何も起きない。
        QTemporaryDir dir;
        const QString path = dir.filePath("config.json");
        Backend first(path, Backend::Mode::Detached);
        Backend second(path, Backend::Mode::Detached);
        QSignalSpy firstChanges(&first, &Backend::stateChanged);

        first.setDeviceEnabled(false);
        QTRY_VERIFY(!second.selectedDeviceEnabled());
        first.setAutoSwitch(false);
        const QString gameId = first.addProfile("Game", "steam");
        first.useProfile(gameId);
        QTRY_COMPARE(second.inUseProfileId(), gameId);
        first.selectControl("thumb_1");
        first.setBindingKeyCombo({"Ctrl"}, "Z");
        first.setStickMode("8way");
        first.selectDevice("viper-v3-pro");
        QVERIFY(first.addDpiStage(1600));
        QTRY_COMPARE(second.config().toJson(), first.config().toJson());
        // ここまでの9回の操作のほかに、読み直しによる変更の知らせは出ていない。
        QTest::qWait(150);
        QCOMPARE(firstChanges.count(), 9);

        // 読めないファイルに変わったら、そのことを知らせて、今の設定を使い続ける。
        QVERIFY(write(path, "{ not json"));
        QTRY_COMPARE(second.problems().size(), 1);
        QVERIFY(second.problems().first().startsWith("Could not read config: "));
        QCOMPARE(second.inUseProfileId(), gameId);
        QTRY_COMPARE(first.problems().size(), 1);
        first.selectDevice("tartarus-v2-pro");
        first.setDeviceEnabled(true);
        QTRY_VERIFY(second.selectedDeviceEnabled());
        QVERIFY(second.problems().isEmpty());
    }

    void runtimeStateSurvivesTheSocket() {
        omapse::RuntimeState state;
        state.running = true;
        state.querying = true;
        state.permissions.uinputWritable = true;
        state.permissions.unreadableDeviceIds = {"viper-v3-pro"};
        state.dockStatus = omapse::DockStatus::Unsupported;
        state.dockError = "no answer";
        state.unsupportedDockProductId = 0x00b8;
        state.lastError = "stopped";
        omapse::DetectedDevice naga;
        naga.deviceId = "naga-v3-pro";
        naga.hardwareName = "Razer Mouse Dock Pro";
        naga.vendorId = 0x1532;
        naga.productId = 0x00a4;
        naga.eventPaths = {"/dev/input/event5", "/dev/input/event6"};
        naga.unreadablePaths = {"/dev/input/event6"};
        naga.link = omapse::DeviceLink::Dock;
        naga.mouseAvailable = false;
        state.devices.insert(naga.deviceId, naga);
        state.attachedPlates.insert("naga-v3-pro", "12");
        state.profiles.insert("naga-v3-pro", "game");

        const omapse::RuntimeState back = omapse::RuntimeState::fromJson(state.toJson());
        QVERIFY(back.known);
        QCOMPARE(back.toJson(), state.toJson());
        QCOMPARE(back.dockStatus, omapse::DockStatus::Unsupported);
        QCOMPARE(back.unsupportedDockProductId, uint16_t(0x00b8));
        const omapse::DetectedDevice dev = back.devices.value("naga-v3-pro");
        QCOMPARE(dev.productId, uint16_t(0x00a4));
        QCOMPARE(dev.link, omapse::DeviceLink::Dock);
        QVERIFY(!dev.mouseAvailable);
        QVERIFY(!dev.readable());
        QCOMPARE(dev.eventPaths.size(), 2);
    }

    void daemonServerTracksItsClients() {
        QTemporaryDir dir;
        const QString socket = dir.filePath("daemon.sock");
        QVERIFY(!omapse::DaemonClient::answers(socket));
        omapse::DaemonServer server;
        QVERIFY(server.listen(socket));
        QVERIFY(omapse::DaemonClient::answers(socket));

        QSignalSpy wanted(&server, &omapse::DaemonServer::presenceWanted);
        QSignalSpy starts(&server, &omapse::DaemonServer::startRequested);
        QSignalSpy stops(&server, &omapse::DaemonServer::stopRequested);
        {
            omapse::DaemonClient client(socket);
            QTRY_VERIFY(client.connected());
            client.requestStart();
            client.requestStop();
            client.requestPresence(true);
            QTRY_COMPARE(wanted.count(), 1);
            QCOMPARE(wanted.last().first().toBool(), true);
            QCOMPARE(starts.count(), 1);
            QCOMPARE(stops.count(), 1);
        }
        // 画面が閉じたら、その画面のための確認はやめる。
        QTRY_COMPARE(wanted.count(), 2);
        QCOMPARE(wanted.last().first().toBool(), false);

        // 前のデーモンがソケットを残していても、待ち受けを始められる。
        QVERIFY(write(dir.filePath("stale.sock"), "left behind"));
        omapse::DaemonServer next;
        QVERIFY(next.listen(dir.filePath("stale.sock")));
    }

    void screenFollowsTheDaemon() {
        QTemporaryDir dir;
        const QString config = dir.filePath("config.json");
        const QString socket = dir.filePath("daemon.sock");
        const auto missing = [](const Backend &backend) {
            return backend.problems().join('\n').contains("The Omapse daemon is not running");
        };

        // デーモンがいない間、画面はそのことを知らせる。
        Backend screen(config, Backend::Mode::Client, nullptr, "/bin/false", dir.filePath("hyprland.sock"), socket);
        QVERIFY(missing(screen));
        QVERIFY(!screen.remapperRunning());

        // デーモン役は機器に触らない。後から待ち受けを始めても、画面はつながる。
        auto daemon = std::make_unique<Backend>(config, Backend::Mode::Detached);
        QVERIFY(daemon->serveDaemon(socket));
        QTRY_VERIFY(!missing(screen));

        // 画面の「開始」はデーモンに届き、その結果が画面に返る。
        screen.toggleRemapper();
        QTRY_VERIFY(screen.problems().contains("The remapper stopped: Hardware access is disabled"));

        // 押された入力は、選んでいる機器のものだけを図に出す。
        emit daemon->controlActivity("viper-v3-pro", "left", true);
        emit daemon->controlActivity("tartarus-v2-pro", "thumb_1", true);
        QTRY_COMPARE(screen.activeControlId(), QString("thumb_1"));

        // 使用中のプロファイルは、デーモンが設定を読み直して使い始めてから変わる。
        screen.setAutoSwitch(false);
        const QString gameId = screen.addProfile("Game");
        screen.useProfile(gameId);
        QCOMPARE(screen.inUseProfileId(), QString("default"));
        QTRY_COMPARE(screen.inUseProfileId(), gameId);
        QCOMPARE(daemon->inUseProfileId(), gameId);

        // デーモンが終わると、画面は受け取った状態を捨てる。
        daemon.reset();
        QTRY_VERIFY(missing(screen));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        QTemporaryDir hypr;
        QVERIFY(write(hypr.filePath("response.json"), "{}"));
        QVERIFY(write(hypr.filePath("clients.json"),
                      R"([{"class":"omapse","title":"Omapse","focusHistoryID":0},
                          {"class":"foot","title":"~","focusHistoryID":1},
                          {"class":"chromium","title":"Docs","focusHistoryID":2}])"));
        Backend backend(dir.filePath("config.json"), Backend::Mode::Detached, nullptr, fakeHyprctl(hypr.path()));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QQuickItem *root = window->contentItem();
        auto *title = item(root, "profileTitle");
        QVERIFY(title);
        QCOMPARE(title->property("text").toString(), QString("Default"));
        QCOMPARE(backend.selectedDeviceId(), QString("tartarus-v2-pro"));
        QCOMPARE(backend.activeStickMode(), QString("4way"));
        QCOMPARE(backend.controls().size(), 35);

        auto *width15 = item(root, "diagonalWidth_15");
        auto *width30 = item(root, "diagonalWidth_30");
        auto *width45 = item(root, "diagonalWidth_45");
        QVERIFY(width15 && width30 && width45);
        QVERIFY(width45->property("isCurrent").toBool());
        click(window, width15);
        QVERIFY(width15->property("isCurrent").toBool());
        click(window, width30);
        QVERIFY(width30->property("isCurrent").toBool());

        // 4方向のスティックを斜めに倒している間は、図にない斜めの代わりに、上と左の2つを強調する。
        QVERIFY(item(root, "deviceCanvas"));
        item(root, "deviceCanvas")->setProperty("activeControlId", "dpad_up_left");
        QVERIFY(item(root, "ctrl_dpad_up")->property("isPressed").toBool());
        QVERIFY(item(root, "ctrl_dpad_left")->property("isPressed").toBool());
        QVERIFY(!item(root, "ctrl_dpad_down")->property("isPressed").toBool());
        item(root, "deviceCanvas")->setProperty("activeControlId", "");

        // Mでスティックのモードを順に切り替える: 4方向 -> 8方向 -> アナログ -> 4方向。
        QTest::keyClick(window, Qt::Key_M);
        QCOMPARE(backend.activeStickMode(), QString("8way"));
        QCOMPARE(backend.controls().size(), 39);
        QVERIFY(!width30->isVisible());
        QTest::keyClick(window, Qt::Key_M);
        QCOMPARE(backend.activeStickMode(), QString("analog"));
        QVERIFY(!width30->isVisible());
        QCOMPARE(backend.selectedControlId(), QString("stick_analog"));
        QVERIFY(item(root, "analog_right"));
        click(window, item(root, "analog_right"));
        QCOMPARE(backend.activeAnalogStick(), QString("right"));
        QTest::keyClick(window, Qt::Key_M);
        QCOMPARE(backend.activeStickMode(), QString("4way"));

        // 図の右上の切り替えでもモードを選べる。
        QVERIFY(width30->isVisible() && width30->property("isCurrent").toBool());
        QVERIFY(item(root, "stickMode_8way"));
        click(window, item(root, "stickMode_8way"));
        QCOMPARE(backend.activeStickMode(), QString("8way"));
        // 8方向では、斜めのコントロールだけを強調する。
        item(root, "deviceCanvas")->setProperty("activeControlId", "dpad_up_left");
        QVERIFY(item(root, "ctrl_dpad_up_left")->property("isPressed").toBool());
        QVERIFY(!item(root, "ctrl_dpad_up")->property("isPressed").toBool());
        item(root, "deviceCanvas")->setProperty("activeControlId", "");
        // スティックの向きも図の右上で選ぶ。
        QVERIFY(!backend.activeStickRotated());
        click(window, item(root, "stickDirection_rotated"));
        QVERIFY(backend.activeStickRotated());
        click(window, item(root, "stickDirection_unrotated"));
        QVERIFY(!backend.activeStickRotated());

        // Nか「+ 新規」で、空いている番号の名前のプロファイルができ、名前の欄がそのまま打ち直せる状態になる。
        // 入力中は1文字のショートカットが効かない。
        auto *nameBox = item(root, "profileNameBox");
        auto *nameInput = item(nameBox, "input");
        QTest::keyClick(window, Qt::Key_N);
        QCOMPARE(backend.editProfileId(), QString("profile-2"));
        QCOMPARE(backend.editProfileName(), QString("Profile 2"));
        QCOMPARE(backend.inUseProfileId(), QString("default"));
        QTRY_VERIFY(nameInput->hasActiveFocus());
        // 新しいプロファイルのスティックは4方向で、名前に含まれるMを打っても切り替わらない。
        type(window, "Game 2");
        QCOMPARE(backend.activeStickMode(), QString("4way"));
        QVERIFY(width45->property("isCurrent").toBool());
        QCOMPARE(backend.selectedDeviceId(), QString("tartarus-v2-pro"));
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(backend.editProfileName(), QString("Game 2"));
        QCOMPARE(title->property("text").toString(), QString("Game 2"));
        QCOMPARE(item(root, "settingsHeading")->property("text").toString(), QString("Settings for “Game 2”"));
        QVERIFY(!nameInput->hasActiveFocus());
        click(window, item(root, "newProfileButton"));
        QCOMPARE(backend.editProfileName(), QString("Profile 3"));
        QTRY_VERIFY(nameInput->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        backend.deleteProfile(backend.editProfileId());
        backend.selectProfile("profile-2");

        // 連動アプリは、開いているアプリの一覧から選ぶ。Omapse自身は一覧に出ない。
        auto *addApp = item(root, "addAppButton");
        auto *picker = window->findChild<QObject *>("appPicker");
        QVERIFY(addApp && addApp->isVisible() && picker);
        click(window, addApp);
        QTRY_VERIFY(picker->property("opened").toBool());
        QTRY_VERIFY(popupItem(picker, "app_foot"));
        QVERIFY(popupItem(picker, "app_chromium"));
        QVERIFY(!popupItem(picker, "app_omapse"));
        click(window, popupItem(picker, "app_foot"));
        QCOMPARE(backend.editProfileRules(), QStringList({"foot"}));
        QTRY_VERIFY(!picker->property("visible").toBool());

        // 一覧にないアプリは、クラス名を入力して足す。足したアプリは一覧から消える。チップを押すと外す。
        click(window, addApp);
        QTRY_VERIFY(picker->property("opened").toBool());
        QTRY_VERIFY(!popupItem(picker, "app_foot"));
        auto *classBox = popupItem(picker, "appClassBox");
        click(window, classBox);
        QTRY_VERIFY(item(classBox, "input")->hasActiveFocus());
        type(window, "steam_app_*");
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(backend.editProfileRules(), QStringList({"foot", "steam_app_*"}));
        QTRY_VERIFY(!picker->property("visible").toBool());
        QTRY_VERIFY(item(root, "rule_steam_app_*"));
        click(window, item(root, "rule_steam_app_*"));
        QTRY_VERIFY(item(root, "rule_foot"));
        click(window, item(root, "rule_foot"));
        QVERIFY(backend.editProfileRules().isEmpty());

        // 一覧を押すと編集対象だけが変わる。
        click(window, item(root, "profile_default"));
        QCOMPARE(backend.editProfileId(), QString("default"));
        QVERIFY(!addApp->isVisible());
        QVERIFY(!item(root, "deleteProfileButton")->isVisible());
        click(window, item(root, "profile_profile-2"));
        QCOMPARE(backend.editProfileId(), QString("profile-2"));

        // 自動切替がオフのときだけ「このプロファイルを使う」が出る。
        auto *useButton = item(root, "useProfileButton");
        QVERIFY(useButton && !useButton->isVisible());
        click(window, item(root, "autoSwitchToggle"));
        QVERIFY(!backend.autoSwitch());
        QVERIFY(useButton->isVisible());
        click(window, useButton);
        QCOMPARE(backend.inUseProfileId(), QString("profile-2"));
        QVERIFY(!useButton->isVisible());

        // 名前の欄で名前を変える。
        QCOMPARE(nameBox->property("text").toString(), QString("Game 2"));
        click(window, nameBox);
        QTRY_VERIFY(item(nameBox, "input")->hasActiveFocus());
        type(window, "!");
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(backend.editProfileName(), QString("Game 2!"));
        QVERIFY(!item(nameBox, "input")->hasActiveFocus());

        // 割り当てを変えると右列と中央の件数に出る。
        QVERIFY(item(root, "ctrl_k02"));
        click(window, item(root, "ctrl_k02"));
        QCOMPARE(backend.selectedControlId(), QString("k02"));
        backend.setBindingKeyCombo({"Ctrl", "Shift"}, "KEY_F13");
        auto *bindingValue = item(root, "currentBindingValue");
        QVERIFY(bindingValue);
        QCOMPARE(bindingValue->property("text").toString(), QString("Ctrl+Shift+F13"));
        QCOMPARE(backend.remappedCount(), 1);
        QCOMPARE(item(root, "profileSubtitle")->property("text").toString(), QString("In use · 1 binding changed"));

        // Rでキーを記録する。記録中はショートカットにせず、押したキーを割り当てる。
        auto *editor = item(root, "bindingEditor");
        QTest::keyClick(window, Qt::Key_R);
        QTRY_VERIFY(editor->property("capturing").toBool());
        QTest::keyClick(window, Qt::Key_M);
        QTRY_VERIFY(!editor->property("capturing").toBool());
        QCOMPARE(bindingValue->property("text").toString(), QString("M"));
        // モードはプロファイルごとなので、新しいプロファイルは4方向のまま。
        QCOMPARE(backend.activeStickMode(), QString("4way"));

        // Shiftを押しながら出した記号は、Shift付きの割り当てになり、一覧ではその記号の行が選ばれる。
        auto *keyCombo = item(root, "keyCombo");
        QVERIFY(keyCombo);
        QTest::keyClick(window, Qt::Key_R);
        QTRY_VERIFY(editor->property("capturing").toBool());
        QTest::keyClick(window, Qt::Key_Exclam, Qt::ShiftModifier);
        QTRY_VERIFY(!editor->property("capturing").toBool());
        QCOMPARE(bindingValue->property("text").toString(), QString("Shift+1"));
        QCOMPARE(keyCombo->property("currentText").toString(), QString("!"));
        // 一覧で同じキーのShiftなしの行を選ぶとShiftが外れ、記号の行を選ぶとShiftが付く。
        const auto pickKey = [&](const QString &label) {
            const QVariantList options = backend.keyOptions();
            for (int i = 0; i < options.size(); ++i) {
                if (options[i].toMap().value("label").toString() == label)
                    return QMetaObject::invokeMethod(keyCombo, "activated", Q_ARG(int, i));
            }
            return false;
        };
        QVERIFY(pickKey("1"));
        QCOMPARE(bindingValue->property("text").toString(), QString("1"));
        QVERIFY(pickKey("@"));
        QCOMPARE(bindingValue->property("text").toString(), QString("Shift+2"));
        QCOMPARE(keyCombo->property("currentText").toString(), QString("@"));
        // Shiftで変わらないキーの行は、修飾キーをそのままにする。
        QVERIFY(pickKey("F5"));
        QCOMPARE(bindingValue->property("text").toString(), QString("Shift+F5"));
        QVERIFY(pickKey("M"));

        // キーを選ぶ前でも修飾キーを選べる。修飾キーだけの割り当てになり、全部外すと既定の動作へ戻る。
        click(window, item(root, "ctrl_k03"));
        click(window, item(root, "mode_key"));
        QTRY_VERIFY(item(root, "mod_Ctrl")->isVisible());
        click(window, item(root, "mod_Ctrl"));
        QCOMPARE(backend.selectedControl().value("bindingText").toString(), QString("Ctrl"));
        QVERIFY(!editor->property("capturing").toBool());
        click(window, item(root, "mod_Shift"));
        QCOMPARE(bindingValue->property("text").toString(), QString("Ctrl+Shift"));
        // 右側の修飾キーは、左側と別に選べる。
        click(window, item(root, "mod_RAlt"));
        QCOMPARE(bindingValue->property("text").toString(), QString("Ctrl+Shift+RAlt"));
        QCOMPARE(backend.selectedControl().value("modifiers").toStringList(), QStringList({"Ctrl", "Shift", "RAlt"}));
        click(window, item(root, "mod_RAlt"));
        click(window, item(root, "mod_Ctrl"));
        click(window, item(root, "mod_Shift"));
        QCOMPARE(backend.selectedControl().value("kind").toString(), QString("default"));
        QCOMPARE(editor->property("shownKind").toString(), QString("key"));
        QVERIFY(item(root, "mod_Ctrl")->isVisible());
        click(window, item(root, "ctrl_k02"));

        // 右列の切り替えで無効にし、標準へ戻す。
        click(window, item(root, "mode_disabled"));
        QCOMPARE(backend.selectedControl().value("kind").toString(), QString("disabled"));
        click(window, item(root, "mode_default"));
        QCOMPARE(backend.remappedCount(), 0);

        // 削除は確認してから。Escapeで閉じたら消さない。
        auto *confirm = window->findChild<QObject *>("confirm");
        click(window, item(root, "deleteProfileButton"));
        QTRY_VERIFY(confirm->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!confirm->property("visible").toBool());
        QCOMPARE(backend.profiles().size(), 2);
        click(window, item(root, "deleteProfileButton"));
        QTRY_VERIFY(confirm->property("opened").toBool());
        auto *accept = confirm->findChild<QQuickItem *>("confirmAccept");
        QVERIFY(accept);
        click(window, accept);
        QTRY_VERIFY(!confirm->property("visible").toBool());
        QCOMPARE(backend.profiles().size(), 1);
        QCOMPARE(title->property("text").toString(), QString("Default"));

        // つながっておらず、設定も変えていない機器はタブに出ない。「ほかのデバイス」から選ぶとタブに出る。
        auto *dpiBox = item(root, "dpiBox");
        QVERIFY(dpiBox && !dpiBox->isVisible());
        auto *otherMenu = window->findChild<QObject *>("otherDevicesMenu");
        const auto pickOther = [&](const QString &deviceId) {
            click(window, item(root, "otherDevicesButton"));
            QTRY_VERIFY(otherMenu->property("opened").toBool());
            QTRY_VERIFY(popupItem(otherMenu, "otherDevice_" + deviceId));
            click(window, popupItem(otherMenu, "otherDevice_" + deviceId));
            QCOMPARE(backend.selectedDeviceId(), deviceId);
            QTRY_VERIFY(item(root, "device_" + deviceId));
            QTRY_VERIFY(!otherMenu->property("visible").toBool());
        };
        QVERIFY(item(root, "device_tartarus-v2-pro"));
        QVERIFY(!item(root, "device_viper-v3-pro"));
        pickOther("viper-v3-pro");
        // マウスでは、DPIのステージを左の列で足し、押して有効にし、×で消す。
        QVERIFY(dpiBox->isVisible());
        click(window, dpiBox);
        QTRY_VERIFY(item(dpiBox, "input")->hasActiveFocus());
        type(window, "1600");
        QTest::keyClick(window, Qt::Key_Return);
        type(window, "800");
        QTest::keyClick(window, Qt::Key_Return);
        // 足せない値は欄に残る。
        type(window, "5");
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(dpiBox->property("text").toString(), QString("5"));
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(backend.dpiStages(), (QVariantList{800, 1600}));
        QCOMPARE(backend.dpiStage(), 1);
        QTRY_VERIFY(item(root, "dpi_800"));
        click(window, item(root, "dpi_800"));
        QCOMPARE(backend.dpiStage(), 0);
        click(window, item(item(root, "dpi_1600"), "remove"));
        QCOMPARE(backend.dpiStages(), (QVariantList{800}));
        pickOther("naga-v3-pro");
        QCOMPARE(backend.selectedSidePlate(), QString("12"));
        QTRY_VERIFY(item(root, "plate_6"));
        // 機器がないので、付いているプレートは分からない。
        QVERIFY(backend.attachedSidePlate().isEmpty());
        QVERIFY(!item(root, "attachedPlate")->isVisible());
        click(window, item(root, "plate_6"));
        QCOMPARE(backend.selectedSidePlate(), QString("6"));
        QCOMPARE(backend.controls().size(), 19);

        // Hで、図と右列をHypershiftレイヤーに切り替える。Hypershiftのボタン自身は、そこでは変えられない。
        auto *layerNote = item(root, "layerNote");
        auto *fnAction = item(root, "hypershiftAction");
        QVERIFY(layerNote && fnAction);
        QVERIFY(!layerNote->isVisible());
        QTest::keyClick(window, Qt::Key_H);
        QVERIFY(backend.hypershiftLayer());
        QVERIFY(layerNote->isVisible());
        QCOMPARE(layerNote->property("text").toString(),
                 QString("These bindings apply while a Hypershift button is held."));
        click(window, item(root, "ctrl_right_side"));
        QVERIFY(item(root, "lockedNote")->isVisible());
        QVERIFY(!item(root, "mode_key")->isVisible());
        QTest::keyClick(window, Qt::Key_R);
        QVERIFY(!editor->property("capturing").toBool());
        // ほかの入力の割り当ては、Hypershiftレイヤーに入る。標準レイヤーの右列には、その動作を添える。
        click(window, item(root, "ctrl_p6_1"));
        QVERIFY(!item(root, "lockedNote")->isVisible());
        QVERIFY(item(root, "ctrl_p6_1")->property("isInherited").toBool());
        click(window, item(root, "mode_key"));
        click(window, item(root, "mod_Ctrl"));
        QCOMPARE(bindingValue->property("text").toString(), QString("Ctrl"));
        QVERIFY(!item(root, "ctrl_p6_1")->property("isInherited").toBool());
        click(window, item(root, "layer_standard"));
        QVERIFY(!backend.hypershiftLayer());
        QCOMPARE(backend.selectedControl().value("kind").toString(), QString("default"));
        QVERIFY(fnAction->isVisible());
        QCOMPARE(fnAction->property("text").toString(), QString("With Hypershift: Ctrl"));
        // Hypershiftのボタンがなくなると、Hypershiftレイヤーで割り当て方を案内する。
        click(window, item(root, "ctrl_right_side"));
        backend.setBindingDisabled();
        click(window, item(root, "layer_hypershift"));
        QCOMPARE(layerNote->property("text").toString(),
                 QString("No button is Hypershift. Assign Hypershift to a button in the Standard layer first."));
        click(window, item(root, "ctrl_p6_1"));
        click(window, item(root, "mode_default"));
        QTest::keyClick(window, Qt::Key_H);
        click(window, item(root, "ctrl_right_side"));
        click(window, item(root, "mode_default"));
        QCOMPARE(backend.remappedCount(), 0);

        // キーボードを選ぶ。Fnとの組み合わせがあるキーは、右列にそのキーを出す。
        pickOther("blackwidow-v4-75");
        QCOMPARE(backend.controls().size(), 90);
        QTRY_VERIFY(item(root, "ctrl_key_pageup"));
        click(window, item(root, "ctrl_key_pageup"));
        QCOMPARE(backend.selectedControlId(), QString("key_pageup"));
        QVERIFY(fnAction->isVisible());
        QCOMPARE(fnAction->property("text").toString(), QString("With Hypershift: Home"));
        click(window, item(root, "ctrl_key_q"));
        QCOMPARE(backend.selectedControlId(), QString("key_q"));
        QVERIFY(!fnAction->isVisible());
        // 右側の修飾キーは、一覧から割り当て先に選ぶ。
        click(window, item(root, "ctrl_key_up"));
        backend.setBindingKeyCombo({}, "KEY_RIGHTSHIFT");
        QCOMPARE(bindingValue->property("text").toString(), QString("Right Shift"));
        click(window, item(root, "mode_default"));
        QCOMPARE(backend.remappedCount(), 0);

        // 設定を変えた機器はタブに残り、変えていないキーボードは、ほかを選ぶとタブから消える。
        click(window, item(root, "device_tartarus-v2-pro"));
        QCOMPARE(backend.selectedDeviceId(), QString("tartarus-v2-pro"));
        QTRY_VERIFY(!item(root, "device_blackwidow-v4-75"));
        QVERIFY(item(root, "otherDevicesButton")->isVisible());
        // 数字は、タブの並びで機器を選ぶ。
        QTest::keyClick(window, Qt::Key_3);
        QCOMPARE(backend.selectedDeviceId(), QString("naga-v3-pro"));
        QTest::keyClick(window, Qt::Key_4);
        QCOMPARE(backend.selectedDeviceId(), QString("naga-v3-pro"));
        QTest::keyClick(window, Qt::Key_1);
        QCOMPARE(backend.selectedDeviceId(), QString("tartarus-v2-pro"));

        // 機器がないので開始できず、理由を中央の知らせに出す。
        auto *banner = item(root, "problemBanner");
        QVERIFY(banner);
        auto *engineButton = item(root, "engineButton");
        QVERIFY(engineButton);
        QCOMPARE(engineButton->property("text").toString(), QString("Start"));

        // Spaceは開始と停止を切り替える。押し続けている間の自動リピートでは切り替えない。
        QSignalSpy toggled(&backend, &Backend::engineChanged);
        QTest::simulateEvent(window, true, Qt::Key_Space, Qt::NoModifier, " ", false);
        QTRY_VERIFY(toggled.count() > 0);
        QCoreApplication::processEvents();
        const qsizetype afterPress = toggled.count();
        QTest::simulateEvent(window, true, Qt::Key_Space, Qt::NoModifier, " ", true);
        QTest::simulateEvent(window, false, Qt::Key_Space, Qt::NoModifier, " ", false);
        QCoreApplication::processEvents();
        QCOMPARE(toggled.count(), afterPress);

        // ?でショートカットの一覧を開き、Escapeで閉じる。
        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(OmapseTests)
#include "omapse_tests.moc"
