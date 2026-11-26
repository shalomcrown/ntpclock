#pragma once

#include <QString>
#include <QStringList>

//================================================================================
// What a headless run produces. The defaults are the contract with the next
// stage of the video pipeline, so changing one is a breaking change.
struct HeadlessConfig {
    int width = 1280;
    int height = 720;
    int fps = 30;
    // "-" is standard output. Anything else is a file or FIFO path.
    QString output = QStringLiteral("-");
    // Seconds to hold the first frame until NTP has answered. Zero starts
    // at once, with the unsynced warning painted in the footer.
    int waitSyncSeconds = 5;
    // Stop after this many frames. Zero runs until the output is closed or
    // the process is told to stop.
    int frames = 0;
};

//================================================================================
// Accepts "1280x720" or "1280X720". Returns false for anything else.
bool parseSize(const QString& text, int* width, int* height);

//================================================================================
// Empty when the settings can be used, otherwise a sentence saying what to fix.
QString headlessProblem(const HeadlessConfig& config);

//================================================================================
// Bytes in one frame: BGRx, four bytes a pixel, no padding between rows.
qint64 headlessFrameBytes(const HeadlessConfig& config);

//================================================================================
// JSON the next pipeline stage reads to learn how to consume the frames:
// the version, the frame format, and the GStreamer caps and parser to use.
QString describeJson(const HeadlessConfig& config, const QString& version);

//================================================================================
// True when the arguments ask for something the command line handles
// (headless output, a description, help, or the version). The graphical app
// ignores every other argument.
bool wantsCommandLine(const QStringList& arguments);
