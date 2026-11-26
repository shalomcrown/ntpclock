#include "HeadlessConfig.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace {
constexpr int kMinWidth = 160;
constexpr int kMinHeight = 90;
constexpr int kMaxWidth = 7680;
constexpr int kMaxHeight = 4320;
constexpr int kMaxFps = 120;
constexpr int kMaxWaitSeconds = 3600;
}  // namespace

//================================================================================
bool parseSize(const QString& text, int* width, int* height) {
    const QStringList parts = text.trimmed().toLower().split(QLatin1Char('x'));
    if (parts.size() != 2) {
        return false;
    }
    bool widthOk = false;
    bool heightOk = false;
    const int parsedWidth = parts[0].toInt(&widthOk);
    const int parsedHeight = parts[1].toInt(&heightOk);
    if (widthOk == false || heightOk == false) {
        return false;
    }
    *width = parsedWidth;
    *height = parsedHeight;
    return true;
}

//================================================================================
QString headlessProblem(const HeadlessConfig& config) {
    if (config.width < kMinWidth || config.height < kMinHeight || config.width > kMaxWidth ||
        config.height > kMaxHeight) {
        return QStringLiteral("The size must be between %1x%2 and %3x%4.")
                .arg(kMinWidth)
                .arg(kMinHeight)
                .arg(kMaxWidth)
                .arg(kMaxHeight);
    }
    if (config.fps < 1 || config.fps > kMaxFps) {
        return QStringLiteral("The frame rate must be between 1 and %1.").arg(kMaxFps);
    }
    if (config.waitSyncSeconds < 0 || config.waitSyncSeconds > kMaxWaitSeconds) {
        return QStringLiteral("The NTP wait must be between 0 and %1 seconds.").arg(kMaxWaitSeconds);
    }
    if (config.frames < 0) {
        return QStringLiteral("The frame count cannot be negative.");
    }
    if (config.output.isEmpty()) {
        return QStringLiteral("The output must be - for standard output, or a path.");
    }
    return QString();
}

//================================================================================
qint64 headlessFrameBytes(const HeadlessConfig& config) {
    return static_cast<qint64>(config.width) * config.height * 4;
}

//================================================================================
QString describeJson(const HeadlessConfig& config, const QString& version) {
    const QString caps = QStringLiteral("video/x-raw,format=BGRx,width=%1,height=%2,framerate=%3/1")
                                 .arg(config.width)
                                 .arg(config.height)
                                 .arg(config.fps);
    const QString parser = QStringLiteral("rawvideoparse width=%1 height=%2 format=bgrx framerate=%3/1")
                                   .arg(config.width)
                                   .arg(config.height)
                                   .arg(config.fps);
    QJsonObject headless;
    headless.insert(QStringLiteral("flag"), QStringLiteral("--headless"));
    headless.insert(QStringLiteral("width"), config.width);
    headless.insert(QStringLiteral("height"), config.height);
    headless.insert(QStringLiteral("fps"), config.fps);
    headless.insert(QStringLiteral("pixel_format"), QStringLiteral("BGRx"));
    headless.insert(QStringLiteral("stride"), config.width * 4);
    headless.insert(QStringLiteral("frame_bytes"), headlessFrameBytes(config));
    headless.insert(QStringLiteral("output"), config.output == QLatin1String("-") ? QStringLiteral("stdout") : config.output);
    headless.insert(QStringLiteral("wait_sync_seconds"), config.waitSyncSeconds);
    headless.insert(QStringLiteral("frames"), config.frames);
    headless.insert(QStringLiteral("gst_caps"), caps);
    headless.insert(QStringLiteral("gst_parser"), parser);
    headless.insert(QStringLiteral("stops_on"),
                    QJsonArray{QStringLiteral("SIGTERM"), QStringLiteral("SIGINT"), QStringLiteral("output closed"),
                               QStringLiteral("frame count reached")});

    QJsonObject root;
    root.insert(QStringLiteral("name"), QStringLiteral("ntpclock"));
    root.insert(QStringLiteral("version"), version);
    root.insert(QStringLiteral("interface"), 1);
    root.insert(QStringLiteral("modes"), QJsonArray{QStringLiteral("gui"), QStringLiteral("headless")});
    root.insert(QStringLiteral("headless"), headless);
    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented));
}

//================================================================================
bool wantsCommandLine(const QStringList& arguments) {
    for (int index = 1; index < arguments.size(); ++index) {
        const QString& argument = arguments[index];
        if (argument == QLatin1String("--headless") || argument == QLatin1String("--describe") ||
            argument == QLatin1String("--help") || argument == QLatin1String("-h") ||
            argument == QLatin1String("--version") || argument == QLatin1String("-v")) {
            return true;
        }
    }
    return false;
}
