#include "HeadlessSource.h"

#include "ClockWidget.h"
#include "FrameSink.h"
#include "NtpService.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <memory>

#if defined(Q_OS_UNIX)
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {
std::atomic<int> g_stopRequested{0};

//================================================================================
void say(const QString& text) {
    std::fprintf(stderr, "ntpclock: %s\n", text.toLocal8Bit().constData());
}

#if defined(Q_OS_UNIX)
//================================================================================
void requestStop(int) {
    g_stopRequested = 1;
}

//================================================================================
// No SA_RESTART, so a signal that arrives while opening a FIFO still ends the
// wait for a reader.
void installStopHandlers() {
    struct sigaction action {};
    action.sa_handler = requestStop;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    for (const int signal : {SIGINT, SIGTERM, SIGHUP}) {
        sigaction(signal, &action, nullptr);
    }
}

//================================================================================
// Opens the output. "-" is standard output, which must not be a terminal.
// Returns -1 and says why when it cannot be used.
int openOutput(const QString& output, bool* owned) {
    *owned = false;
    if (output == QLatin1String("-")) {
        if (::isatty(STDOUT_FILENO)) {
            say(QStringLiteral("refusing to write raw video to a terminal. Pipe or redirect standard output, or use "
                               "--output with a file or FIFO."));
            return -1;
        }
        return STDOUT_FILENO;
    }
    const QByteArray path = output.toLocal8Bit();
    // Opening a FIFO waits for a reader, so the stop signal has to interrupt it.
    int fd = -1;
    while (fd < 0) {
        fd = ::open(path.constData(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd >= 0) {
            break;
        }
        if (errno == EINTR && g_stopRequested == 0) {
            continue;
        }
        say(QStringLiteral("cannot open %1 for writing").arg(output));
        return -1;
    }
    *owned = true;
    return fd;
}
#endif
}  // namespace

//================================================================================
HeadlessSource::HeadlessSource(const HeadlessConfig& config, std::function<ClockSnapshot()> source, QObject* parent)
        : QObject(parent), m_config(config) {
    m_clock = new ClockWidget();
    m_clock->setSource(std::move(source));
    m_clock->resize(config.width, config.height);
}

//================================================================================
HeadlessSource::~HeadlessSource() {
    delete m_clock;
}

//================================================================================
QImage HeadlessSource::renderFrame() {
    QImage frame(m_config.width, m_config.height, QImage::Format_RGB32);
    frame.fill(Qt::black);
    m_clock->render(&frame);
    return frame;
}

//================================================================================
int HeadlessSource::timingValue() const {
    return m_clock->timingValue();
}

//================================================================================
qint64 HeadlessSource::displayEpochMs() const {
    return m_clock->displayEpochMs();
}

//================================================================================
int runHeadless(const HeadlessConfig& config) {
#if defined(Q_OS_UNIX)
    const QString problem = headlessProblem(config);
    if (problem.isEmpty() == false) {
        say(problem);
        return 2;
    }
    if (QFontDatabase::families().isEmpty()) {
        say(QStringLiteral("this machine has no fonts, so the digits cannot be drawn. Install one, for example: "
                           "sudo apt install fonts-dejavu-core"));
        return 3;
    }
    bool ownsOutput = false;
    installStopHandlers();
    const int fd = openOutput(config.output, &ownsOutput);
    if (fd < 0) {
        return g_stopRequested != 0 ? 0 : (config.output == QLatin1String("-") ? 2 : 4);
    }

    // The network is assumed to be allowed. Nothing is asked or remembered.
    NtpService service;
    service.start();
    HeadlessSource source(config, [&service] { return service.snapshot(); });
    auto sink = std::make_unique<FrameSink>(fd);

    int exitCode = 0;
    QElapsedTimer run;
    run.start();
    const qint64 frameNs = 1000000000LL / config.fps;
    qint64 index = 0;
    int rendered = 0;
    QTimer frameTimer;
    frameTimer.setTimerType(Qt::PreciseTimer);
    frameTimer.setSingleShot(true);
    QTimer syncTimer;
    syncTimer.setTimerType(Qt::PreciseTimer);

    const auto finish = [&](int code) {
        exitCode = code;
        frameTimer.stop();
        syncTimer.stop();
        QCoreApplication::quit();
    };
    QObject::connect(&frameTimer, &QTimer::timeout, [&] {
        if (g_stopRequested != 0 || sink->failed()) {
            finish(0);
            return;
        }
        const bool counted = config.frames > 0;
        sink->submit(source.renderFrame(), counted);
        ++rendered;
        if (counted && rendered >= config.frames) {
            sink->flush(15000);
            finish(0);
            return;
        }
        // Frames land on a steady grid. A frame that ran long skips the
        // deadlines it missed instead of bursting to catch up.
        const qint64 nowNs = run.nsecsElapsed();
        ++index;
        if (index * frameNs <= nowNs) {
            index = nowNs / frameNs + 1;
        }
        const qint64 waitMs = std::max<qint64>(0, (index * frameNs - nowNs) / 1000000LL);
        frameTimer.start(static_cast<int>(waitMs));
    });
    const auto beginFrames = [&] {
        syncTimer.stop();
        say(QStringLiteral("streaming %1x%2 at %3 fps, BGRx").arg(config.width).arg(config.height).arg(config.fps));
        run.restart();
        index = 0;
        frameTimer.start(0);
    };
    if (config.waitSyncSeconds <= 0) {
        QTimer::singleShot(0, beginFrames);
    } else {
        QObject::connect(&syncTimer, &QTimer::timeout, [&] {
            if (g_stopRequested != 0) {
                finish(0);
                return;
            }
            if (service.snapshot().synced) {
                say(QStringLiteral("clock synced to %1").arg(service.snapshot().server));
                beginFrames();
            } else if (run.elapsed() >= static_cast<qint64>(config.waitSyncSeconds) * 1000) {
                say(QStringLiteral("NTP did not answer in %1 s. Streaming anyway; the footer shows the warning.")
                            .arg(config.waitSyncSeconds));
                beginFrames();
            }
        });
        syncTimer.start(50);
    }
    // A stop signal sets a flag. This timer notices it while no frame is due.
    QTimer stopWatch;
    QObject::connect(&stopWatch, &QTimer::timeout, [&] {
        if (g_stopRequested != 0) {
            finish(0);
        }
    });
    stopWatch.start(100);

    QCoreApplication::exec();
    if (sink->dropped() > 0) {
        say(QStringLiteral("dropped %1 frames because the reader was slow").arg(sink->dropped()));
    }
    if (sink->failed() && g_stopRequested == 0) {
        say(QStringLiteral("the output closed"));
    }
    // The writer thread must be gone before its descriptor is closed.
    sink.reset();
    if (ownsOutput) {
        ::close(fd);
    }
    return exitCode;
#else
    Q_UNUSED(config);
    say(QStringLiteral("headless output is only available on Linux."));
    return 2;
#endif
}
