// omapse — Omarchy/Hyprlandで動く、Razer機器向けのキーリマッパー。

#include <QCoreApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonDocument>
#include <QKeySequence>
#include <QLockFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#include <csignal>
#include <cstdio>
#include <iostream>

#include "backend.h"
#include "dockprobe.h"
#include "evdevrunner.h"
#include "onboard.h"
#include "theme.h"
#include "translator.h"

namespace {

bool needsNoDisplay(int argc, char *argv[]) {
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == "--help" || arg == "-h" || arg == "--version" || arg == "-v"
            || arg == "devices" || arg == "status" || arg == "daemon" || arg == "onboard") {
            return true;
        }
    }
    return false;
}

void printHelp() {
    std::cout << "Omapse — key remapper for Razer devices on Omarchy\n\n"
              << "Usage:\n"
              << "  omapse [open]             Launch the GUI window\n"
              << "  omapse daemon             Run the remapper in the background, with no window\n"
              << "  omapse devices [--json]   List supported and connected Razer devices\n"
              << "  omapse status [--json]    Show current config, profiles, and permissions\n"
              << "  omapse onboard [--json]   Read the button assignments stored on a docked Naga V3 Pro\n"
              << "  omapse --version          Show version\n"
              << "  omapse --help             Show this help\n";
}

void handleSignal(int) {
    QCoreApplication::quit();
}

// Dock宛とマウス宛の命令は、トランザクションIDで分かれる。値はOpenRazerと同じ。
constexpr uint8_t kMouseTransactionId = 0x1f;
constexpr uint16_t kNagaV3ProWireless = 0x00e8;

/// DockにつながったNaga V3 Proの本体メモリを読んで表示する。本体は書き換えない。
int runOnboard(bool json) {
    using namespace omapse;
    const QString hidraw = EvdevRunner::scanSysfs().dock.hidrawPath;
    if (hidraw.isEmpty()) {
        std::cerr << "omapse onboard: no Mouse Dock Pro found\n";
        return 1;
    }
    const DockQueryResult dock = queryDockSlots(hidraw);
    if (!dock.error.isEmpty()) {
        std::cerr << "omapse onboard: " << dock.error.toStdString() << "\n";
        return 1;
    }
    if (!dock.paired.contains(DockSlot{kNagaV3ProWireless, true})) {
        std::cerr << "omapse onboard: no Naga V3 Pro is answering through the dock\n";
        return 1;
    }

    const QList<OnboardButton> buttons = nagaV3ProOnboardButtons();
    RazerHid hid(hidraw);
    const OnboardSnapshot snapshot = readOnboardAssignments(hid, kMouseTransactionId, buttons);
    if (!snapshot.error.isEmpty()) {
        std::cerr << "omapse onboard: " << snapshot.error.toStdString() << "\n";
        return 1;
    }
    if (json) {
        std::cout << QJsonDocument(snapshot.toJson()).toJson(QJsonDocument::Indented).toStdString();
        return 0;
    }
    QHash<uint8_t, const char *> names;
    for (const OnboardButton &button : buttons)
        names.insert(button.id, button.name);
    for (const ButtonAssignment &a : snapshot.assignments) {
        std::cout << "profile " << int(a.profile) << "\t" << (a.layer ? "hypershift" : "normal") << "\t"
                  << names.value(a.button) << "\t" << assignmentKindName(a.kind).toStdString() << "\t"
                  << a.data.toHex(' ').toStdString() << "\n";
    }
    return 0;
}

int runCli(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    app.setApplicationName("omapse");
    app.setApplicationVersion("0.1.0");

    const QStringList args = app.arguments().mid(1);
    const QString cmd = args.isEmpty() ? QString() : args.first();
    const bool json = args.contains("--json");

    if (cmd == "--help" || cmd == "-h") {
        printHelp();
        return 0;
    }
    if (cmd == "--version" || cmd == "-v") {
        std::cout << "omapse " << app.applicationVersion().toStdString() << "\n";
        return 0;
    }

    // デーモンが動いていれば、機器には触らずデーモンに尋ねる。
    const auto cliMode = [] {
        return omapse::DaemonClient::answers(omapse::daemonSocketPath()) ? Backend::Mode::Client
                                                                         : Backend::Mode::Hardware;
    };

    if (cmd == "devices") {
        Backend backend({}, cliMode());
        backend.waitForDevices();
        if (json) {
            std::cout << QJsonDocument(backend.devicesJson()).toJson(QJsonDocument::Indented).toStdString();
        } else {
            for (const auto &v : backend.devices()) {
                const auto m = v.toMap();
                std::cout << m.value("id").toString().toStdString() << "\t"
                          << m.value("state").toString().leftJustified(9).toStdString() << "\t"
                          << m.value("name").toString().toStdString() << "\n";
            }
        }
        return 0;
    }

    if (cmd == "status") {
        Backend backend({}, cliMode());
        backend.waitForDevices();
        if (json) {
            std::cout << QJsonDocument(backend.statusJson()).toJson(QJsonDocument::Indented).toStdString();
        } else {
            std::cout << "Permissions: " << (backend.permissionOk() ? "ok" : "missing") << "\n";
            if (!backend.statusMessage().isEmpty())
                std::cout << "Status: " << backend.statusMessage().toStdString() << "\n";
            for (const QString &problem : backend.problems())
                std::cout << "Problem: " << problem.toStdString() << "\n";
        }
        return 0;
    }

    if (cmd == "onboard")
        return runOnboard(json);

    if (cmd == "daemon") {
        // 機器に触る前にロックを取る。続けて2つ起動されても、同じ機器を取り合わないようにするため。
        QLockFile lock(omapse::daemonSocketPath() + ".lock");
        lock.setStaleLockTime(0);
        if (!lock.tryLock()) {
            std::cerr << "omapse daemon: already running\n";
            return 1;
        }
        std::signal(SIGINT, handleSignal);
        std::signal(SIGTERM, handleSignal);
        Backend backend({}, Backend::Mode::Hardware);
        QString error;
        if (!backend.serveDaemon({}, &error)) {
            std::cerr << "omapse daemon: cannot listen on " << omapse::daemonSocketPath().toStdString() << ": "
                      << error.toStdString() << "\n";
            return 1;
        }
        // 始められなくても終了しない。原因は画面に出て、直した後に画面から始められる。
        if (!backend.startRemapper()) {
            for (const QString &problem : backend.problems())
                std::cerr << "omapse daemon: " << problem.toStdString() << "\n";
        }
        return app.exec();
    }

    std::cerr << "Unknown command: " << cmd.toStdString() << "\n";
    return 1;
}

} // namespace

int main(int argc, char *argv[]) {
    // 画面の要らないCLIとデーモンのサブコマンドは、QGuiApplicationが
    // ディスプレイサーバーを探す前に処理する。
    if (needsNoDisplay(argc, argv))
        return runCli(argc, argv);

    QGuiApplication app(argc, argv);
    app.setApplicationName("omapse");
    app.setApplicationVersion("0.1.0");

    app.setDesktopFileName("omapse");
    app.setWindowIcon(QIcon::fromTheme("omapse", QIcon(":/omapse.svg")));

    QQuickStyle::setStyle("Material");

    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QObject::connect(&translator, &Translator::changed, &backend, &Backend::refreshTranslations);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
