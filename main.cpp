#include "AppIcon.h"
#include "HeadlessConfig.h"
#include "HeadlessSource.h"
#include "MainWindow.h"
#include "ScreenAwake.h"
#include "ntpclock_version.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QTextStream>

#include <cstdio>

//================================================================================
int main(int argc, char* argv[]) {
    QStringList rawArguments;
    for (int index = 0; index < argc; ++index) {
        rawArguments.append(QString::fromLocal8Bit(argv[index]));
    }
    // Headless runs, and the help and version text, must work on a machine
    // with no display. An explicit QT_QPA_PLATFORM is left alone.
    const bool commandLine = wantsCommandLine(rawArguments);
    if (commandLine && qEnvironmentVariableIsSet("QT_QPA_PLATFORM") == false) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("ntpclock"));
    QApplication::setApplicationName(QStringLiteral("ntpclock"));
    QApplication::setApplicationDisplayName(QStringLiteral("NTP Clock"));
    QApplication::setApplicationVersion(QStringLiteral(NTPCLOCK_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("ntpclock"));

    if (commandLine) {
        const HeadlessConfig defaults;
        QCommandLineParser parser;
        parser.setApplicationDescription(QStringLiteral(
                "NTP clock for measuring video latency. With --headless it draws no window and writes raw video "
                "frames, so another program can stream them."));
        const QCommandLineOption helpOption = parser.addHelpOption();
        const QCommandLineOption versionOption = parser.addVersionOption();
        const QCommandLineOption headlessOption(QStringLiteral("headless"),
                                                QStringLiteral("Write raw BGRx frames, with no window, camera, or "
                                                               "network prompt."));
        const QCommandLineOption describeOption(QStringLiteral("describe"),
                                                QStringLiteral("Print JSON that describes the frame format, then exit."));
        const QCommandLineOption sizeOption(QStringLiteral("size"),
                                            QStringLiteral("Frame size. Default %1x%2.").arg(defaults.width).arg(defaults.height),
                                            QStringLiteral("WxH"));
        const QCommandLineOption fpsOption(QStringLiteral("fps"),
                                           QStringLiteral("Frames a second. Default %1.").arg(defaults.fps),
                                           QStringLiteral("N"));
        const QCommandLineOption outputOption(QStringLiteral("output"),
                                              QStringLiteral("Where frames go: - for standard output (default), or a "
                                                             "file or FIFO path."),
                                              QStringLiteral("PATH"));
        const QCommandLineOption framesOption(QStringLiteral("frames"),
                                              QStringLiteral("Stop after N frames. Default 0, which runs until stopped."),
                                              QStringLiteral("N"));
        const QCommandLineOption waitOption(QStringLiteral("wait-sync"),
                                            QStringLiteral("Hold the first frame up to SECONDS for NTP to answer. "
                                                           "Default %1. Zero starts at once.")
                                                    .arg(defaults.waitSyncSeconds),
                                            QStringLiteral("SECONDS"));
        parser.addOptions({headlessOption, describeOption, sizeOption, fpsOption, outputOption, framesOption, waitOption});
        if (parser.parse(app.arguments()) == false) {
            std::fprintf(stderr, "ntpclock: %s\n", parser.errorText().toLocal8Bit().constData());
            return 2;
        }
        if (parser.isSet(helpOption)) {
            parser.showHelp(0);
        }
        if (parser.isSet(versionOption)) {
            parser.showVersion();
        }

        HeadlessConfig config;
        const auto number = [&](const QCommandLineOption& option, int* value, const char* name) {
            if (parser.isSet(option) == false) {
                return true;
            }
            bool ok = false;
            const int parsed = parser.value(option).toInt(&ok);
            if (ok == false) {
                std::fprintf(stderr, "ntpclock: %s needs a whole number\n", name);
                return false;
            }
            *value = parsed;
            return true;
        };
        if (parser.isSet(sizeOption) && parseSize(parser.value(sizeOption), &config.width, &config.height) == false) {
            std::fprintf(stderr, "ntpclock: --size needs a value like 1280x720\n");
            return 2;
        }
        if (number(fpsOption, &config.fps, "--fps") == false || number(framesOption, &config.frames, "--frames") == false ||
            number(waitOption, &config.waitSyncSeconds, "--wait-sync") == false) {
            return 2;
        }
        if (parser.isSet(outputOption)) {
            config.output = parser.value(outputOption);
        }
        const QString problem = headlessProblem(config);
        if (problem.isEmpty() == false) {
            std::fprintf(stderr, "ntpclock: %s\n", problem.toLocal8Bit().constData());
            return 2;
        }
        if (parser.isSet(describeOption)) {
            QTextStream(stdout) << describeJson(config, QStringLiteral(NTPCLOCK_VERSION));
            return 0;
        }
        if (parser.isSet(headlessOption)) {
            return runHeadless(config);
        }
        std::fprintf(stderr, "ntpclock: add --headless to write frames, or --describe to see the format\n");
        return 2;
    }

    QApplication::setWindowIcon(AppIcon::icon());
    QObject::connect(&app, &QCoreApplication::aboutToQuit, [] { ScreenAwake::setKeepAwake(false); });
    MainWindow window;
    window.showFullScreen();
    return QApplication::exec();
}
