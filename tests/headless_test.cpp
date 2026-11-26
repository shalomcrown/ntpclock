#include "FrameSink.h"
#include "HeadlessConfig.h"
#include "HeadlessSource.h"
#include "NtpTime.h"
#include "TimingBlock.h"

#include <QByteArray>
#include <QDateTime>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStringList>

#include <chrono>
#include <thread>

#include <gtest/gtest.h>

#if defined(Q_OS_UNIX)
#include <unistd.h>
#endif

namespace {
//================================================================================
ClockSnapshot syncedSnapshot() {
    ClockSnapshot snapshot;
    snapshot.networkAllowed = true;
    snapshot.synced = true;
    snapshot.lastNtpUs = NtpTime::systemNowUs();
    snapshot.server = QStringLiteral("test");
    return snapshot;
}

//================================================================================
// Runs the real program. The camera is never touched, and NTP is not needed:
// every run passes --wait-sync 0 and the sync that follows just fails offline.
QProcess* runProgram(const QStringList& arguments, QByteArray* out, QByteArray* err) {
    auto* process = new QProcess();
    process->start(QStringLiteral(NTPCLOCK_BINARY), arguments);
    process->waitForFinished(120000);
    *out = process->readAllStandardOutput();
    *err = process->readAllStandardError();
    return process;
}
}  // namespace

//================================================================================
TEST(HeadlessConfig, DefaultsAre1280By720At30Fps) {
    const HeadlessConfig config;
    EXPECT_EQ(config.width, 1280);
    EXPECT_EQ(config.height, 720);
    EXPECT_EQ(config.fps, 30);
    EXPECT_EQ(config.output, QStringLiteral("-"));
    EXPECT_EQ(headlessProblem(config), QString());
    EXPECT_EQ(headlessFrameBytes(config), 1280 * 720 * 4);
}

//================================================================================
TEST(HeadlessConfig, ParsesSizesAndRejectsTheRest) {
    int width = 0;
    int height = 0;
    ASSERT_TRUE(parseSize(QStringLiteral("1920x1080"), &width, &height));
    EXPECT_EQ(width, 1920);
    EXPECT_EQ(height, 1080);
    ASSERT_TRUE(parseSize(QStringLiteral(" 640X360 "), &width, &height));
    EXPECT_EQ(width, 640);
    EXPECT_EQ(height, 360);
    EXPECT_FALSE(parseSize(QStringLiteral("1280"), &width, &height));
    EXPECT_FALSE(parseSize(QStringLiteral("1280x"), &width, &height));
    EXPECT_FALSE(parseSize(QStringLiteral("axb"), &width, &height));
    EXPECT_FALSE(parseSize(QStringLiteral("1x2x3"), &width, &height));
}

//================================================================================
TEST(HeadlessConfig, RefusesSettingsThatCannotBeDrawn) {
    HeadlessConfig config;
    config.width = 10;
    EXPECT_NE(headlessProblem(config), QString());
    config = HeadlessConfig();
    config.height = 100000;
    EXPECT_NE(headlessProblem(config), QString());
    config = HeadlessConfig();
    config.fps = 0;
    EXPECT_NE(headlessProblem(config), QString());
    config.fps = 500;
    EXPECT_NE(headlessProblem(config), QString());
    config = HeadlessConfig();
    config.frames = -1;
    EXPECT_NE(headlessProblem(config), QString());
    config = HeadlessConfig();
    config.output.clear();
    EXPECT_NE(headlessProblem(config), QString());
}

//================================================================================
TEST(HeadlessConfig, DescribesTheFramesForTheNextStage) {
    HeadlessConfig config;
    config.width = 640;
    config.height = 360;
    config.fps = 25;
    const QJsonObject root = QJsonDocument::fromJson(describeJson(config, QStringLiteral("9.9.9")).toUtf8()).object();
    EXPECT_EQ(root.value(QStringLiteral("name")).toString(), QStringLiteral("ntpclock"));
    EXPECT_EQ(root.value(QStringLiteral("version")).toString(), QStringLiteral("9.9.9"));
    EXPECT_EQ(root.value(QStringLiteral("interface")).toInt(), 1);
    const QJsonObject headless = root.value(QStringLiteral("headless")).toObject();
    EXPECT_EQ(headless.value(QStringLiteral("pixel_format")).toString(), QStringLiteral("BGRx"));
    EXPECT_EQ(headless.value(QStringLiteral("frame_bytes")).toInteger(), 640 * 360 * 4);
    EXPECT_EQ(headless.value(QStringLiteral("stride")).toInt(), 640 * 4);
    EXPECT_EQ(headless.value(QStringLiteral("gst_caps")).toString(),
              QStringLiteral("video/x-raw,format=BGRx,width=640,height=360,framerate=25/1"));
    EXPECT_EQ(headless.value(QStringLiteral("gst_parser")).toString(),
              QStringLiteral("rawvideoparse width=640 height=360 format=bgrx framerate=25/1"));
}

//================================================================================
TEST(HeadlessConfig, OnlyCommandLineRequestsLeaveTheWindowAlone) {
    EXPECT_FALSE(wantsCommandLine({QStringLiteral("ntpclock")}));
    EXPECT_FALSE(wantsCommandLine({QStringLiteral("ntpclock"), QStringLiteral("--size"), QStringLiteral("10x10")}));
    EXPECT_TRUE(wantsCommandLine({QStringLiteral("ntpclock"), QStringLiteral("--headless")}));
    EXPECT_TRUE(wantsCommandLine({QStringLiteral("ntpclock"), QStringLiteral("--describe")}));
    EXPECT_TRUE(wantsCommandLine({QStringLiteral("ntpclock"), QStringLiteral("--version")}));
    EXPECT_TRUE(wantsCommandLine({QStringLiteral("ntpclock"), QStringLiteral("-h")}));
}

//================================================================================
// A frame is the whole clock with no window. The timing block on it reads
// back as the value painted, and the painted time is the time it was drawn.
TEST(HeadlessSource, RendersAFrameWhoseBlockReadsBack) {
    HeadlessConfig config;
    HeadlessSource source(config, [] { return syncedSnapshot(); });
    const qint64 before = QDateTime::currentMSecsSinceEpoch();
    const QImage frame = source.renderFrame();
    const qint64 after = QDateTime::currentMSecsSinceEpoch();
    ASSERT_EQ(frame.size(), QSize(1280, 720));
    ASSERT_EQ(frame.format(), QImage::Format_RGB32);
    ASSERT_GE(source.timingValue(), 0);
    EXPECT_GE(source.displayEpochMs(), before - 1);
    EXPECT_LE(source.displayEpochMs(), after + 1);

    const std::optional<TimingHit> hit = findTimingBlock(frame);
    ASSERT_TRUE(hit.has_value());
    EXPECT_EQ(hit->value, source.timingValue());

    // The block is the in-band measurement. The digit reader is tuned for
    // photographs and is not exact on a clean synthetic frame, so only the
    // block's own reading is asserted here.
    const LatencyReading reading = measureLatency(frame, source.timingValue(), source.displayEpochMs());
    ASSERT_TRUE(reading.ok);
    EXPECT_EQ(reading.clockValue, source.timingValue());
}

//================================================================================
TEST(HeadlessSource, FollowsTheRequestedSize) {
    HeadlessConfig config;
    config.width = 640;
    config.height = 360;
    HeadlessSource source(config, [] { return syncedSnapshot(); });
    const QImage frame = source.renderFrame();
    EXPECT_EQ(frame.size(), QSize(640, 360));
    const std::optional<TimingHit> hit = findTimingBlock(frame);
    ASSERT_TRUE(hit.has_value());
    EXPECT_EQ(hit->value, source.timingValue());
}

#if defined(Q_OS_UNIX)
//================================================================================
TEST(FrameSink, WritesEveryFrameInOrderWhenAskedToWait) {
    int fds[2];
    ASSERT_EQ(::pipe(fds), 0);
    QByteArray received;
    std::thread reader([&] {
        char buffer[8192];
        for (;;) {
            const ssize_t count = ::read(fds[0], buffer, sizeof(buffer));
            if (count <= 0) {
                return;
            }
            received.append(buffer, static_cast<qsizetype>(count));
        }
    });
    QByteArray expected;
    {
        FrameSink sink(fds[1]);
        for (int index = 0; index < 3; ++index) {
            QImage frame(16, 8, QImage::Format_RGB32);
            frame.fill(QColor(index * 50, 20, 200));
            expected.append(reinterpret_cast<const char*>(frame.constBits()), frame.sizeInBytes());
            EXPECT_TRUE(sink.submit(frame, true));
        }
        EXPECT_TRUE(sink.flush(5000));
        EXPECT_EQ(sink.written(), 3);
        EXPECT_EQ(sink.dropped(), 0);
        EXPECT_FALSE(sink.failed());
    }
    ::close(fds[1]);
    reader.join();
    ::close(fds[0]);
    EXPECT_EQ(received, expected);
}

//================================================================================
// A reader that never reads must not hold up the clock. The late frames are
// dropped, and a reader that goes away is reported instead of crashing.
TEST(FrameSink, DropsFramesForAStalledReaderAndReportsAClosedOne) {
    int fds[2];
    ASSERT_EQ(::pipe(fds), 0);
    QImage big(1024, 1024, QImage::Format_RGB32);
    big.fill(Qt::white);
    {
        FrameSink sink(fds[1]);
        EXPECT_TRUE(sink.submit(big));
        int accepted = 0;
        for (int attempt = 0; attempt < 5; ++attempt) {
            if (sink.submit(big)) {
                ++accepted;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        EXPECT_EQ(accepted, 0);
        EXPECT_GE(sink.dropped(), 5);
        EXPECT_FALSE(sink.failed());
        ::close(fds[0]);
        for (int wait = 0; wait < 100 && sink.failed() == false; ++wait) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        EXPECT_TRUE(sink.failed());
        EXPECT_FALSE(sink.submit(big));
    }
    ::close(fds[1]);
}

//================================================================================
// Destroying a sink whose reader is stalled must not hang.
TEST(FrameSink, StopsPromptlyWhileTheReaderIsStalled) {
    int fds[2];
    ASSERT_EQ(::pipe(fds), 0);
    QImage big(1024, 1024, QImage::Format_RGB32);
    big.fill(Qt::white);
    const auto started = std::chrono::steady_clock::now();
    {
        FrameSink sink(fds[1]);
        EXPECT_TRUE(sink.submit(big));
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    const auto elapsed = std::chrono::steady_clock::now() - started;
    EXPECT_LT(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 2000);
    ::close(fds[0]);
    ::close(fds[1]);
}

//================================================================================
// The real program with no window: exactly the frames asked for, in the
// format it describes, with a readable timing block, and no prompt.
TEST(HeadlessProgram, WritesTheRequestedFramesToStandardOutput) {
    QByteArray out;
    QByteArray err;
    QProcess* process = runProgram({QStringLiteral("--headless"), QStringLiteral("--size"), QStringLiteral("640x360"),
                                    QStringLiteral("--fps"), QStringLiteral("15"), QStringLiteral("--frames"),
                                    QStringLiteral("3"), QStringLiteral("--wait-sync"), QStringLiteral("0")},
                                   &out, &err);
    EXPECT_EQ(process->exitStatus(), QProcess::NormalExit);
    EXPECT_EQ(process->exitCode(), 0) << err.toStdString();
    delete process;
    const qsizetype frameBytes = 640 * 360 * 4;
    ASSERT_EQ(out.size(), frameBytes * 3);
    for (int index = 0; index < 3; ++index) {
        const QImage frame(reinterpret_cast<const uchar*>(out.constData()) + index * frameBytes, 640, 360, 640 * 4,
                           QImage::Format_RGB32);
        EXPECT_TRUE(findTimingBlock(frame).has_value()) << "frame " << index;
    }
}

//================================================================================
TEST(HeadlessProgram, DescribesItselfWithoutDrawingAnything) {
    QByteArray out;
    QByteArray err;
    QProcess* process = runProgram({QStringLiteral("--describe"), QStringLiteral("--size"), QStringLiteral("320x180")},
                                   &out, &err);
    EXPECT_EQ(process->exitCode(), 0) << err.toStdString();
    delete process;
    const QJsonObject root = QJsonDocument::fromJson(out).object();
    ASSERT_FALSE(root.isEmpty()) << out.toStdString();
    EXPECT_EQ(root.value(QStringLiteral("headless")).toObject().value(QStringLiteral("width")).toInt(), 320);
}

//================================================================================
TEST(HeadlessProgram, RefusesBadSettingsWithExitCodeTwo) {
    QByteArray out;
    QByteArray err;
    QProcess* process = runProgram({QStringLiteral("--headless"), QStringLiteral("--size"), QStringLiteral("10x10")},
                                   &out, &err);
    EXPECT_EQ(process->exitCode(), 2);
    EXPECT_TRUE(out.isEmpty());
    EXPECT_FALSE(err.isEmpty());
    delete process;
}
#endif
